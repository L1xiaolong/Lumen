param(
    [ValidateSet("dev", "debug", "release", "package")]
    [string]$Mode = "dev",

    [ValidateSet("msys2", "msvc")]
    [string]$Toolchain = "msys2",

    [string]$Msys2Ucrt64 = $env:MSYS2_UCRT64,
    [string]$VcpkgRoot = $(if ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } else { $env:VCPKG_INSTALLATION_ROOT }),
    [string]$QtRoot = $(if ($env:Qt6_DIR) { $env:Qt6_DIR } else { $env:QT_ROOT_DIR }),

    [string]$GitHubRepository = $env:MVPVIEW_GITHUB_REPOSITORY,
    [string]$UpdateMirrorHost = $env:MVPVIEW_UPDATE_MIRROR_HOST,
    [string]$UpdatePublicKey = $env:MVPVIEW_UPDATE_PUBLIC_KEY,
    [string]$InstallerFileName = "",

    [switch]$Clean,
    [switch]$NoZip,
    [int]$Jobs = [Environment]::ProcessorCount,
    [switch]$Help
)

$ErrorActionPreference = "Stop"

function Show-Usage {
    Write-Host @"
Usage:
  .\build_windows.cmd [-Mode dev|debug|release|package] [options]

Commands:
  dev, debug  Build Debug under build\ (default; never writes dist\).
  release     Build Release under build\ (never writes dist\).
  package     Build Release, deploy DLL/QML dependencies, and write dist\.

Examples:
  .\build_windows.cmd -Mode dev
  .\build_windows.cmd -Mode release -Jobs 8
  .\build_windows.cmd -Mode package -Toolchain msys2

Options:
  -Toolchain msys2|msvc  Use MSYS2/UCRT64 Ninja or Visual Studio + official Qt 6 + vcpkg.
  -Msys2Ucrt64 PATH      MSYS2 UCRT64 prefix.
  -VcpkgRoot PATH        vcpkg root containing scripts\buildsystems\vcpkg.cmake (MSVC).
  -QtRoot PATH           Qt 6 prefix for MSVC builds (e.g. from install-qt-action).
  -Clean                 Remove the selected build directory first.
  -NoZip                 Do not also create the optional portable ZIP.
  -Jobs N                Parallel build jobs. Default: CPU core count.

Outputs:
  dev/release  build\windows-* only
  package      dist\Lumen-<version>-windows-x64-setup.exe (plus an optional ZIP)
"@
}

function Find-ApplicationExecutable {
    param([Parameter(Mandatory = $true)][string]$Root)

    $candidate = Get-ChildItem -LiteralPath $Root -Filter "Lumen.exe" -File -Recurse |
        Where-Object { $_.FullName -notmatch "CMakeFiles|_autogen" } |
        Select-Object -First 1
    if ($null -eq $candidate) {
        throw "Lumen.exe was not produced under $Root"
    }
    return $candidate.FullName
}

function Find-WinDeployQt {
    param([string]$QtBin)

    foreach ($name in @("windeployqt6.exe", "windeployqt.exe")) {
        if (-not [string]::IsNullOrWhiteSpace($QtBin)) {
            $candidate = Join-Path $QtBin $name
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
        $command = Get-Command $name -ErrorAction SilentlyContinue
        if ($null -ne $command) { return $command.Source }
    }
    throw "windeployqt was not found. Add the selected Qt bin directory to PATH."
}

function Copy-Msys2DependencyClosure {
    param(
        [Parameter(Mandatory = $true)][string]$TargetDir,
        [Parameter(Mandatory = $true)][string]$Prefix
    )

    $prefixBin = Join-Path $Prefix "bin"
    $objdump = Join-Path $prefixBin "objdump.exe"
    if (-not (Test-Path -LiteralPath $objdump)) {
        $command = Get-Command objdump.exe -ErrorAction SilentlyContinue
        if ($null -eq $command) {
            throw "objdump.exe is required to deploy the MSYS2 DLL dependency closure."
        }
        $objdump = $command.Source
    }

    $queue = [System.Collections.Generic.Queue[string]]::new()
    $visited = [System.Collections.Generic.HashSet[string]]::new(
        [System.StringComparer]::OrdinalIgnoreCase)
    Get-ChildItem -LiteralPath $TargetDir -File -Recurse |
        Where-Object { $_.Extension -in @(".exe", ".dll") } |
        ForEach-Object { $queue.Enqueue($_.FullName) }

    while ($queue.Count -gt 0) {
        $binary = $queue.Dequeue()
        if (-not $visited.Add($binary)) { continue }

        foreach ($line in (& $objdump -p $binary 2>$null)) {
            if ($line -notmatch "DLL Name:\s*(.+\.dll)\s*$") { continue }
            $dllName = $Matches[1].Trim()
            $target = Join-Path $TargetDir $dllName
            if (Test-Path -LiteralPath $target) { continue }

            $source = Join-Path $prefixBin $dllName
            if (Test-Path -LiteralPath $source) {
                Copy-Item -LiteralPath $source -Destination $target
                $queue.Enqueue($target)
            }
        }
    }
}

function Find-Python {
    param([string]$MsysPrefix)

    if (-not [string]::IsNullOrWhiteSpace($MsysPrefix)) {
        foreach ($name in @("python3.exe", "python.exe")) {
            $candidate = Join-Path $MsysPrefix "bin\$name"
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
    }
    foreach ($name in @("python3.exe", "python.exe", "python3", "python")) {
        $command = Get-Command $name -ErrorAction SilentlyContinue
        if ($null -ne $command) { return $command.Source }
    }
    throw "Python 3 was not found. Install Python 3 or add it to PATH."
}

function Test-Msys2DependencyClosure {
    param(
        [Parameter(Mandatory = $true)][string]$TargetDir,
        [Parameter(Mandatory = $true)][string]$Prefix
    )

    $prefixBin = Join-Path $Prefix "bin"
    $objdump = Join-Path $prefixBin "objdump.exe"
    if (-not (Test-Path -LiteralPath $objdump)) {
        $command = Get-Command objdump.exe -ErrorAction SilentlyContinue
        if ($null -eq $command) { throw "objdump.exe is required to audit MSYS2 runtime dependencies." }
        $objdump = $command.Source
    }

    $runtimeDlls = [System.Collections.Generic.HashSet[string]]::new(
        [System.StringComparer]::OrdinalIgnoreCase)
    Get-ChildItem -LiteralPath $prefixBin -Filter "*.dll" -File |
        ForEach-Object { [void]$runtimeDlls.Add($_.Name) }

    $packagedDlls = [System.Collections.Generic.HashSet[string]]::new(
        [System.StringComparer]::OrdinalIgnoreCase)
    Get-ChildItem -LiteralPath $TargetDir -Filter "*.dll" -File |
        ForEach-Object { [void]$packagedDlls.Add($_.Name) }

    $missing = New-Object System.Collections.Generic.List[string]
    Get-ChildItem -LiteralPath $TargetDir -File -Recurse |
        Where-Object { $_.Extension -in @(".exe", ".dll") } |
        ForEach-Object {
            $binary = $_.FullName
            foreach ($line in (& $objdump -p $binary 2>$null)) {
                if ($line -notmatch "DLL Name:\s*(.+\.dll)\s*$") { continue }
                $dllName = $Matches[1].Trim()
                if ($runtimeDlls.Contains($dllName) -and -not $packagedDlls.Contains($dllName)) {
                    $missing.Add("$dllName (required by $binary)")
                }
            }
        }
    if ($missing.Count -gt 0) {
        throw "Windows package audit failed with $($missing.Count) missing UCRT64 dependencies: $($missing -join '; ')"
    }
}

function Find-MakeNsis {
    $command = Get-Command makensis.exe -ErrorAction SilentlyContinue
    if ($null -ne $command) { return $command.Source }

    foreach ($candidate in @(
        (Join-Path $env:ProgramFiles "NSIS\makensis.exe"),
        (Join-Path ${env:ProgramFiles(x86)} "NSIS\makensis.exe")
    )) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    throw "NSIS was not found. For MSYS2/UCRT64, run 'pacman -S mingw-w64-ucrt-x86_64-nsis'; otherwise install NSIS 3.x and add makensis.exe to PATH."
}

function Ensure-MediumExecutableIntegrity {
    param([Parameter(Mandatory = $true)][string[]]$Paths)

    $icacls = Join-Path $env:SystemRoot "System32\icacls.exe"
    if (-not (Test-Path -LiteralPath $icacls)) { return }
    foreach ($path in $Paths) {
        if ([string]::IsNullOrWhiteSpace($path) -or -not (Test-Path -LiteralPath $path)) { continue }
        $aclText = (& $icacls $path 2>$null | Out-String)
        if ($aclText -notmatch "Low Mandatory Level|S-1-16-4096") { continue }
        & $icacls $path /setintegritylevel M 2>$null | Out-Null
        $afterText = (& $icacls $path 2>$null | Out-String)
        if ($afterText -match "Low Mandatory Level|S-1-16-4096") {
            Write-Warning (
                "$path inherited Low Mandatory Level from a parent directory. " +
                "Windows will launch it at Low Integrity Level (blocking writes outside this workspace). " +
                "Run 'icacls `"$path`" /setintegritylevel M' from an Administrator PowerShell window, or copy it to a normal folder outside the workspace before testing."
            )
        }
    }
}

function New-WindowsInstaller {
    param(
        [Parameter(Mandatory = $true)][string]$StageDir,
        [Parameter(Mandatory = $true)][string]$Version,
        [string]$FileName = ""
    )

    $makeNsis = Find-MakeNsis
    $resolvedFileName = if ([string]::IsNullOrWhiteSpace($FileName)) {
        "Lumen-$Version-windows-x64-setup.exe"
    } else {
        $FileName
    }
    $installerPath = Join-Path $ScriptDir "dist\$resolvedFileName"
    $nsisScript = Join-Path $ScriptDir "packaging\windows\installer.nsi"
    $iconPath = Join-Path $ScriptDir "assets\icons\windows\Lumen.ico"
    if (Test-Path -LiteralPath $installerPath) {
        Remove-Item -LiteralPath $installerPath -Force
    }

    $manifestPath = Join-Path $StageDir "install-manifest.txt"
    if (Test-Path -LiteralPath $manifestPath) {
        Remove-Item -LiteralPath $manifestPath -Force
    }
    $stageRoot = (Resolve-Path -LiteralPath $StageDir).Path.TrimEnd('\', '/')
    $manifestLines = New-Object System.Collections.Generic.List[string]
    Get-ChildItem -LiteralPath $stageRoot -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($stageRoot.Length + 1)
        $manifestLines.Add("F|$rel")
    }
    Get-ChildItem -LiteralPath $stageRoot -Recurse -Directory |
        Sort-Object { $_.FullName.Length } -Descending | ForEach-Object {
        $rel = $_.FullName.Substring($stageRoot.Length + 1)
        $manifestLines.Add("D|$rel")
    }
    [System.IO.File]::WriteAllLines($manifestPath, $manifestLines, [System.Text.UTF8Encoding]::new($false))

    Write-Host "Creating Windows installer with $makeNsis"
    & $makeNsis /V3 "/DSTAGE_DIR=$StageDir" "/DOUTPUT_FILE=$installerPath" `
        "/DAPP_VERSION=$Version" "/DAPP_ICON=$iconPath" $nsisScript
    if ($LASTEXITCODE -ne 0) { throw "NSIS failed with exit code $LASTEXITCODE" }
    if (-not (Test-Path -LiteralPath $installerPath)) {
        throw "NSIS did not produce the expected installer: $installerPath"
    }
    $hash = (Get-FileHash -LiteralPath $installerPath -Algorithm SHA256).Hash.ToLowerInvariant()
    Write-Host "SHA-256: $hash"
    Write-Host "Windows installer: $installerPath"
    Ensure-MediumExecutableIntegrity -Paths @($installerPath)
}

function Publish-WindowsPackage {
    param(
        [Parameter(Mandatory = $true)][string]$Executable,
        [Parameter(Mandatory = $true)][string]$QtBin,
        [string]$MsysPrefix
    )

    $stageDir = Join-Path $ScriptDir "build\package-windows-staging"
    $distDir = Join-Path $ScriptDir "dist\Lumen-windows-x64"
    if (Test-Path -LiteralPath $stageDir) {
        Remove-Item -LiteralPath $stageDir -Recurse -Force
    }
    New-Item -ItemType Directory -Path $stageDir | Out-Null

    $targetExe = Join-Path $stageDir "Lumen.exe"
    Copy-Item -LiteralPath $Executable -Destination $targetExe
    # vcpkg's app-local deployment places non-Qt runtime DLLs beside the
    # executable. An incremental build may still have old codec DLLs there.
    Get-ChildItem -LiteralPath (Split-Path -Parent $Executable) -Filter "*.dll" -File |
        Where-Object { $_.Name -notmatch '^(lib)?(heif|de265|dav1d)([.-].+)?\.dll$' } |
        ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $stageDir }
    $codecsSource = Join-Path (Split-Path -Parent $Executable) "codecs"
    if (Test-Path -LiteralPath $codecsSource) {
        $codecsTarget = Join-Path $stageDir "codecs"
        New-Item -ItemType Directory -Force -Path $codecsTarget | Out-Null
        Get-ChildItem -LiteralPath $codecsSource -Filter "lumen_*.dll" -File |
            ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $codecsTarget -Force }
    }
    # vcpkg's app-local deployment places runtime DLLs for the lazy codec plugins next to their
    # build output under src/io/codecs (multi-config or single-config). Stage those transitive
    # codec dependencies beside Lumen.exe so LoadLibrary resolves them on first plugin load.
    $exeDir = Split-Path -Parent $Executable
    $ioCodecsCandidates = @(
        (Join-Path (Split-Path -Parent $exeDir) "src\io\codecs"),
        (Join-Path (Split-Path -Parent $exeDir) "src\io\codecs\$(Split-Path -Leaf $exeDir)"),
        (Join-Path $exeDir "src\io\codecs")
    )
    foreach ($ioCodecsDir in $ioCodecsCandidates) {
        if (-not (Test-Path -LiteralPath $ioCodecsDir)) { continue }
        Get-ChildItem -LiteralPath $ioCodecsDir -Filter "*.dll" -File |
            Where-Object {
                $_.Name -notmatch '^lumen_' -and
                $_.Name -notmatch '^(lib)?(heif|de265|dav1d)([.-].+)?\.dll$' -and
                $_.Name -notmatch '^Qt6'
            } |
            ForEach-Object {
                $dest = Join-Path $stageDir $_.Name
                if (-not (Test-Path -LiteralPath $dest)) {
                    Copy-Item -LiteralPath $_.FullName -Destination $dest
                }
            }
    }
    $crashHelper = Join-Path (Split-Path -Parent $Executable) "mvpview_crash_handler.exe"
    if (-not (Test-Path -LiteralPath $crashHelper)) { throw "Crash helper is missing: $crashHelper" }
    Copy-Item -LiteralPath $crashHelper -Destination (Split-Path -Parent $targetExe)
    # Keep the crash helper and any builds without split debug symbols small.
    # The development binary's separate debug file stays in the build tree.
    if (-not [string]::IsNullOrWhiteSpace($MsysPrefix)) {
        $strip = Join-Path $MsysPrefix "bin\strip.exe"
        if (-not (Test-Path -LiteralPath $strip)) { throw "strip was not found at $strip" }
        Write-Host "Stripping release symbols from the staged executables"
        & $strip -s $targetExe (Join-Path $stageDir "mvpview_crash_handler.exe")
        if ($LASTEXITCODE -ne 0) { throw "strip failed with exit code $LASTEXITCODE" }
    }
    $deployQt = Find-WinDeployQt -QtBin $QtBin
    Write-Host "Deploying Qt and QML dependencies with $deployQt"
    if (-not [string]::IsNullOrWhiteSpace($MsysPrefix)) {
        # Match CI: MSYS2's deploy tool cannot reliably launch qmlimportscanner.
        & $deployQt --release --compiler-runtime --no-translations --no-quick-import $targetExe
        if ($LASTEXITCODE -ne 0) { throw "windeployqt failed with exit code $LASTEXITCODE" }
        $qmlTarget = Join-Path $stageDir "qml"
        New-Item -ItemType Directory -Force -Path $qmlTarget | Out-Null
        foreach ($module in @("QtCore", "QtQml", "QtQuick")) {
            $sourceModule = Join-Path $MsysPrefix "share\qt6\qml\$module"
            if (-not (Test-Path -LiteralPath (Join-Path $sourceModule "qmldir"))) {
                throw "Required Qt QML module is missing: $sourceModule"
            }
            Copy-Item -LiteralPath $sourceModule -Destination $qmlTarget -Recurse
        }
    } else {
        # Official no-ICU Qt 6 (MSVC): omit translations, software OpenGL (20+ MiB),
        # and runtime HLSL compilers (Lumen precompiles all shaders into .qsb at build time).
        & $deployQt --release --compiler-runtime --no-translations --no-opengl-sw `
            --no-system-d3d-compiler --no-system-dxc-compiler `
            --qmldir (Join-Path $ScriptDir "src\qml") $targetExe
        if ($LASTEXITCODE -ne 0) { throw "windeployqt failed with exit code $LASTEXITCODE" }
    }

    # MSYS2's development layout stores QML modules under share\qt6, while
    # windeployqt copies them to qml\ beside the executable. Pin relocatable
    # runtime paths so a copied package never uses the build-time Qt prefix.
    Set-Content -LiteralPath (Join-Path $stageDir "qt.conf") -Encoding Ascii -Value @"
[Paths]
Prefix=.
Plugins=.
QmlImports=qml
Translations=translations
"@

    Write-Host "Pruning optional Qt styles, QML modules, and plugins"
    cmake "-DPACKAGE_ROOT=$stageDir" "-DPACKAGE_PLATFORM=windows" `
        "-DPACKAGE_PRUNE_OPTIONAL_COMPONENTS=ON" `
        -P (Join-Path $ScriptDir "scripts\prune_qt_runtime.cmake")
    if ($LASTEXITCODE -ne 0) { throw "Qt runtime pruning failed with exit code $LASTEXITCODE" }

    $python = Find-Python -MsysPrefix $MsysPrefix
    if (-not [string]::IsNullOrWhiteSpace($MsysPrefix)) {
        Copy-Msys2DependencyClosure -TargetDir $stageDir -Prefix $MsysPrefix
        & $python "$ScriptDir/scripts/prune_windows_qt_dlls.py" $stageDir `
            --objdump (Join-Path $MsysPrefix "bin\objdump.exe") --apply
        if ($LASTEXITCODE -ne 0) { throw "Windows Qt dependency pruning failed" }
        Test-Msys2DependencyClosure -TargetDir $stageDir -Prefix $MsysPrefix
    } else {
        & $python "$ScriptDir/scripts/prune_windows_qt_dlls.py" $stageDir --apply
        if ($LASTEXITCODE -ne 0) { throw "Windows Qt dependency pruning failed" }
    }

    foreach ($dependency in @(
        @{ Name = "Exiv2"; Pattern = "*exiv2*.dll" },
        @{ Name = "LibRaw"; Pattern = "*raw*.dll" },
        @{ Name = "JPEG XL"; Pattern = "*jxl.dll" },
        @{ Name = "OpenEXR"; Pattern = "*OpenEXR*.dll" },
        @{ Name = "LittleCMS2"; Pattern = "*lcms2*.dll" }
    )) {
        $runtimeDll = Get-ChildItem -LiteralPath $stageDir -Filter $dependency.Pattern -File |
            Select-Object -First 1
        if ($null -eq $runtimeDll) {
            throw "$($dependency.Name) runtime DLL was not deployed to $stageDir"
        }
    }

    cmake "-DNOTICE_DESTINATION=$stageDir" -P (Join-Path $ScriptDir "scripts\package_licenses.cmake")
    if ($LASTEXITCODE -ne 0) { throw "License packaging failed with exit code $LASTEXITCODE" }

    $sbomAuditDir = Join-Path $ScriptDir "build\runtime-license-audit-windows\sbom"
    $licenseArgs = @(
        (Join-Path $ScriptDir "scripts\collect_runtime_licenses.py"),
        $stageDir,
        "--exclude-sbom",
        "--sbom-output", $sbomAuditDir
    )
    if (-not [string]::IsNullOrWhiteSpace($MsysPrefix)) {
        $licenseArgs += @("--msys-root", (Split-Path -Parent $MsysPrefix))
    }
    & $python @licenseArgs
    if ($LASTEXITCODE -ne 0) {
        Write-Warning "Runtime license audit is incomplete; packaging will continue. Inspect $stageDir\RUNTIME_DEPENDENCIES.md and set MVPVIEW_RUNTIME_CATALOG to resolve the findings."
    }

    if (Test-Path -LiteralPath $distDir) {
        Remove-Item -LiteralPath $distDir -Recurse -Force
    }
    Copy-Item -LiteralPath $stageDir -Destination $distDir -Recurse
    Ensure-MediumExecutableIntegrity -Paths @(
        (Join-Path $distDir "Lumen.exe"),
        (Join-Path $distDir "mvpview_crash_handler.exe")
    )

    $versionMatch = Select-String -LiteralPath (Join-Path $ScriptDir "CMakeLists.txt") `
        -Pattern "project\(Lumen VERSION ([0-9.]+)" | Select-Object -First 1
    $version = if ($null -ne $versionMatch) { $versionMatch.Matches[0].Groups[1].Value } else { "unknown" }
    if ($version -eq "unknown") { throw "Could not read the project version from CMakeLists.txt" }
    New-WindowsInstaller -StageDir $stageDir -Version $version -FileName $InstallerFileName
    $zipPath = Join-Path $ScriptDir "dist\Lumen-$version-windows-x64.zip"
    if (-not $NoZip) {
        if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
        Compress-Archive -LiteralPath $distDir -DestinationPath $zipPath -CompressionLevel Optimal
        $hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
        Write-Host "SHA-256: $hash"
        Write-Host "Distributable ZIP: $zipPath"
    }
    Write-Host "Distributable directory: $distDir"
}

if ($Help) {
    Show-Usage
    exit 0
}

if (-not $IsWindows -and $PSVersionTable.PSEdition -eq "Core") {
    throw "build_windows.ps1 must be run on Windows."
}

# GNU windres uses ComSpec to launch its C preprocessor. Some automation
# environments omit it even on Windows, which otherwise surfaces as a
# misleading "can't popen ... Bad file descriptor" error.
if ([string]::IsNullOrWhiteSpace($env:ComSpec)) {
    $systemRoot = if ([string]::IsNullOrWhiteSpace($env:SystemRoot)) {
        $env:windir
    } else {
        $env:SystemRoot
    }
    $commandProcessor = Join-Path $systemRoot "System32\cmd.exe"
    if (Test-Path -LiteralPath $commandProcessor) {
        $env:ComSpec = $commandProcessor
        $env:Path = "$(Split-Path -Parent $commandProcessor);$env:Path"
    }
}

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $ScriptDir

$Package = $Mode -eq "package"
$BuildMode = if ($Mode -in @("dev", "debug")) { "debug" } else { "release" }

if ($Toolchain -eq "msys2") {
    if ([string]::IsNullOrWhiteSpace($Msys2Ucrt64)) {
        $qmake = Get-Command qmake -ErrorAction SilentlyContinue
        if ($null -ne $qmake) {
            $Msys2Ucrt64 = (& $qmake.Source -query QT_INSTALL_PREFIX).Trim()
        }
    }
    if ([string]::IsNullOrWhiteSpace($Msys2Ucrt64) -or
        -not (Test-Path -LiteralPath (Join-Path $Msys2Ucrt64 "bin\qmake.exe"))) {
        throw "MSYS2 UCRT64 Qt was not found. Set MSYS2_UCRT64 or put qmake on PATH."
    }

    $Msys2Ucrt64 = (Resolve-Path -LiteralPath $Msys2Ucrt64).Path
    $qtBin = Join-Path $Msys2Ucrt64 "bin"
    $qtLibExecs = Join-Path $Msys2Ucrt64 "share\qt6\bin"
    $env:Path = "$qtLibExecs;$qtBin;$env:Path"
    $BuildDir = Join-Path $ScriptDir "build\windows-msys2-$BuildMode"
    if ($Clean -and (Test-Path -LiteralPath $BuildDir)) {
        Write-Host "Removing build directory: $BuildDir"
        Remove-Item -LiteralPath $BuildDir -Recurse -Force
    }

    $cmakeBuildType = if ($BuildMode -eq "debug") { "Debug" } else { "Release" }
    $configureArgs = @(
        "-S", $ScriptDir, "-B", $BuildDir, "-G", "Ninja",
        "-DCMAKE_PREFIX_PATH=$Msys2Ucrt64", "-DCMAKE_BUILD_TYPE=$cmakeBuildType",
        "-DMVPVIEW_ENABLE_LCMS2=ON"
    )
    if (-not [string]::IsNullOrWhiteSpace($GitHubRepository)) {
        $configureArgs += "-DMVPVIEW_GITHUB_REPOSITORY=$GitHubRepository"
    }
    if (-not [string]::IsNullOrWhiteSpace($UpdateMirrorHost)) {
        $configureArgs += "-DMVPVIEW_UPDATE_MIRROR_HOST=$UpdateMirrorHost"
    }
    if (-not [string]::IsNullOrWhiteSpace($UpdatePublicKey)) {
        $configureArgs += "-DMVPVIEW_UPDATE_PUBLIC_KEY=$UpdatePublicKey"
    }
    # Match the release configuration when this shared prefix also contains
    # the WebP and DICOM development packages.
    $configureArgs += @(
        "-DCMAKE_DISABLE_FIND_PACKAGE_TIFF=OFF",
        "-DCMAKE_DISABLE_FIND_PACKAGE_WebP=ON",
        "-DCMAKE_DISABLE_FIND_PACKAGE_DCMTK=ON"
    )
    Write-Host "Configuring MSYS2/UCRT64 build: $BuildDir"
    cmake @configureArgs
    if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed with exit code $LASTEXITCODE" }
    cmake --build $BuildDir --parallel $Jobs
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed with exit code $LASTEXITCODE" }

    $executable = Find-ApplicationExecutable -Root $BuildDir
    Ensure-MediumExecutableIntegrity -Paths @(
        $executable,
        (Join-Path (Split-Path -Parent $executable) "mvpview_crash_handler.exe")
    )
    if ($Package) {
        Publish-WindowsPackage -Executable $executable -QtBin $qtBin -MsysPrefix $Msys2Ucrt64
    } else {
        Write-Host "Development executable: $executable"
        Write-Host "dist\ was not modified."
    }
    exit 0
}

$Preset = "windows-$BuildMode"
$BuildDir = Join-Path $ScriptDir "build\windows-$BuildMode"
if ($Clean -and (Test-Path -LiteralPath $BuildDir)) {
    Write-Host "Removing build directory: $BuildDir"
    Remove-Item -LiteralPath $BuildDir -Recurse -Force
}

$msvcConfigureArgs = @(
    "--preset", $Preset,
    "-DMVPVIEW_ENABLE_LCMS2=ON",
    "-DCMAKE_DISABLE_FIND_PACKAGE_TIFF=OFF",
    "-DCMAKE_DISABLE_FIND_PACKAGE_WebP=ON",
    "-DCMAKE_DISABLE_FIND_PACKAGE_DCMTK=ON"
)
if (-not [string]::IsNullOrWhiteSpace($VcpkgRoot)) {
    $vcpkgToolchain = Join-Path $VcpkgRoot "scripts\buildsystems\vcpkg.cmake"
    if (-not (Test-Path -LiteralPath $vcpkgToolchain)) {
        throw "vcpkg toolchain file was not found at $vcpkgToolchain"
    }
    $msvcConfigureArgs += @(
        "-DCMAKE_TOOLCHAIN_FILE=$vcpkgToolchain",
        "-DVCPKG_TARGET_TRIPLET=x64-windows"
    )
}
if (-not [string]::IsNullOrWhiteSpace($QtRoot)) {
    $msvcConfigureArgs += "-DCMAKE_PREFIX_PATH=$QtRoot"
}
if (-not [string]::IsNullOrWhiteSpace($GitHubRepository)) {
    $msvcConfigureArgs += "-DMVPVIEW_GITHUB_REPOSITORY=$GitHubRepository"
}
if (-not [string]::IsNullOrWhiteSpace($UpdateMirrorHost)) {
    $msvcConfigureArgs += "-DMVPVIEW_UPDATE_MIRROR_HOST=$UpdateMirrorHost"
}
if (-not [string]::IsNullOrWhiteSpace($UpdatePublicKey)) {
    $msvcConfigureArgs += "-DMVPVIEW_UPDATE_PUBLIC_KEY=$UpdatePublicKey"
}
cmake @msvcConfigureArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed with exit code $LASTEXITCODE" }
cmake --build --preset $Preset --parallel $Jobs
if ($LASTEXITCODE -ne 0) { throw "CMake build failed with exit code $LASTEXITCODE" }
$executable = Find-ApplicationExecutable -Root $BuildDir
Ensure-MediumExecutableIntegrity -Paths @(
    $executable,
    (Join-Path (Split-Path -Parent $executable) "mvpview_crash_handler.exe")
)
if ($Package) {
    $qtBin = ""
    if (-not [string]::IsNullOrWhiteSpace($QtRoot)) {
        foreach ($candidateBin in @(
            (Join-Path $QtRoot "bin"),
            (Join-Path (Split-Path -Parent (Split-Path -Parent $QtRoot)) "bin")
        )) {
            if (Test-Path -LiteralPath (Join-Path $candidateBin "windeployqt.exe")) {
                $qtBin = $candidateBin
                break
            }
        }
    }
    if ([string]::IsNullOrWhiteSpace($qtBin)) {
        $deployCommand = Get-Command windeployqt.exe -ErrorAction SilentlyContinue
        $qtBin = if ($null -ne $deployCommand) { Split-Path -Parent $deployCommand.Source } else { "" }
    }
    Publish-WindowsPackage -Executable $executable -QtBin $qtBin
} else {
    Write-Host "Development executable: $executable"
    Write-Host "dist\ was not modified."
}
