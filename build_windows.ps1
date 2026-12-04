param(
    [ValidateSet("dev", "debug", "release", "package")]
    [string]$Mode = "dev",

    [ValidateSet("msys2", "msvc")]
    [string]$Toolchain = "msys2",

    [string]$Msys2Ucrt64 = $env:MSYS2_UCRT64,

    [switch]$Clean,
    [switch]$NoZip,
    [int]$Jobs = [Environment]::ProcessorCount,
    [switch]$Help
)

$ErrorActionPreference = "Stop"

function Show-Usage {
    Write-Host @"
Usage:
  .\build_windows.ps1 [-Mode dev|debug|release|package] [options]

Commands:
  dev, debug  Build Debug under build\ (default; never writes dist\).
  release     Build Release under build\ (never writes dist\).
  package     Build Release, deploy DLL/QML dependencies, and write dist\.

Examples:
  .\build_windows.ps1 -Mode dev
  .\build_windows.ps1 -Mode release -Jobs 8
  .\build_windows.ps1 -Mode package -Toolchain msys2

Options:
  -Toolchain msys2|msvc  Use MSYS2/UCRT64 Ninja (default) or Visual Studio.
  -Msys2Ucrt64 PATH      MSYS2 UCRT64 prefix.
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

function Ensure-SlimLibheif {
    param([Parameter(Mandatory = $true)][string]$Msys2Ucrt64)

    # Packages use a size-optimized libheif (libde265 and dav1d decoders
    # only) instead of the full-codec MSYS2 distribution package, which
    # drags x265/AOM/SVT-AV1/rav1e/x264/cryptopp into the installer.
    $libheifDll = Join-Path $Msys2Ucrt64 "bin\libheif.dll"
    $licenseMarker = Join-Path $Msys2Ucrt64 "share\licenses\libheif-lumen\COPYING"
    $objdump = Join-Path $Msys2Ucrt64 "bin\objdump.exe"
    if ((Test-Path -LiteralPath $libheifDll) -and
        (Test-Path -LiteralPath $licenseMarker) -and (Test-Path -LiteralPath $objdump)) {
        $imports = @(& $objdump -p $libheifDll 2>$null | Select-String "DLL Name:")
        # Rebuild when objdump produced no imports, when the DLL is the
        # full-codec distribution package (imports libx265), or when it is
        # an older slim build that still bundles the AOM codec.
        if ($imports.Count -gt 0 -and -not ($imports -match "x265|libaom")) { return }
        Write-Host "Replacing the MSYS2 libheif with the size-optimized build."
    }

    $msysRoot = Split-Path -Parent (Split-Path -Parent $Msys2Ucrt64)
    $bash = Join-Path $msysRoot "usr\bin\bash.exe"
    if (-not (Test-Path -LiteralPath $bash)) { throw "MSYS2 bash was not found at $bash" }
    $buildScript = Join-Path $ScriptDir "scripts\build_libheif_msys2.sh"
    if (-not (Test-Path -LiteralPath $buildScript)) { throw "Missing script: $buildScript" }

    Write-Host "Building size-optimized libheif into $Msys2Ucrt64"
    $env:MSYSTEM = "UCRT64"
    $env:LIBHEIF_MSYS2_PREFIX = $Msys2Ucrt64
    $posixScript = (& $bash -lc ("cygpath -u '{0}'" -f ($buildScript -replace '\\', '/'))).Trim()
    if ($LASTEXITCODE -ne 0) { throw "cygpath failed with exit code $LASTEXITCODE" }
    & $bash -lc "exec '$posixScript'"
    if ($LASTEXITCODE -ne 0) { throw "libheif build failed with exit code $LASTEXITCODE" }
}

function New-WindowsInstaller {
    param(
        [Parameter(Mandatory = $true)][string]$StageDir,
        [Parameter(Mandatory = $true)][string]$Version
    )

    $makeNsis = Find-MakeNsis
    $installerPath = Join-Path $ScriptDir "dist\Lumen-$Version-windows-x64-setup.exe"
    $nsisScript = Join-Path $ScriptDir "packaging\windows\installer.nsi"
    $iconPath = Join-Path $ScriptDir "assets\icons\windows\Lumen.ico"
    if (Test-Path -LiteralPath $installerPath) {
        Remove-Item -LiteralPath $installerPath -Force
    }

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
    # executable. Preserve those dependencies when staging an MSVC package.
    Get-ChildItem -LiteralPath (Split-Path -Parent $Executable) -Filter "*.dll" -File |
        ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $stageDir }
    $crashHelper = Join-Path (Split-Path -Parent $Executable) "mvpview_crash_handler.exe"
    if (-not (Test-Path -LiteralPath $crashHelper)) { throw "Crash helper is missing: $crashHelper" }
    Copy-Item -LiteralPath $crashHelper -Destination (Split-Path -Parent $targetExe)
    # The MinGW linker appends COFF symbol data to release executables; strip
    # the staged copies only, leaving the build directory artifacts debuggable.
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
        & $deployQt --release --compiler-runtime --qmldir (Join-Path $ScriptDir "src\qml") $targetExe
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
        -P (Join-Path $ScriptDir "scripts\prune_qt_runtime.cmake")
    if ($LASTEXITCODE -ne 0) { throw "Qt runtime pruning failed with exit code $LASTEXITCODE" }

    if (-not [string]::IsNullOrWhiteSpace($MsysPrefix)) {
        Copy-Msys2DependencyClosure -TargetDir $stageDir -Prefix $MsysPrefix
        python "$ScriptDir/scripts/prune_windows_qt_dlls.py" $stageDir `
            --objdump (Join-Path $MsysPrefix "bin\objdump.exe") --apply
        if ($LASTEXITCODE -ne 0) { throw "Windows Qt dependency pruning failed" }
        # Ship the LGPL notice of the size-optimized libheif build.
        $libheifLicense = Join-Path $MsysPrefix "share\licenses\libheif-lumen\COPYING"
        $libheifDestination = Join-Path $stageDir "licenses\runtime\libheif-lumen\COPYING"
        if ((Test-Path -LiteralPath (Join-Path $stageDir "libheif.dll")) -and
            (Test-Path -LiteralPath $libheifLicense)) {
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $libheifDestination) | Out-Null
            Copy-Item -LiteralPath $libheifLicense -Destination $libheifDestination
        }
    }

    foreach ($dependency in @(
        @{ Name = "Exiv2"; Pattern = "*exiv2*.dll" },
        @{ Name = "LibRaw"; Pattern = "*raw*.dll" },
        @{ Name = "JPEG XL"; Pattern = "*jxl.dll" },
        @{ Name = "OpenEXR"; Pattern = "*OpenEXR*.dll" }
    )) {
        $runtimeDll = Get-ChildItem -LiteralPath $stageDir -Filter $dependency.Pattern -File |
            Select-Object -First 1
        if ($null -eq $runtimeDll) {
            throw "$($dependency.Name) runtime DLL was not deployed to $stageDir"
        }
    }

    cmake "-DNOTICE_DESTINATION=$stageDir" -P (Join-Path $ScriptDir "scripts\package_licenses.cmake")
    if ($LASTEXITCODE -ne 0) { throw "License packaging failed with exit code $LASTEXITCODE" }

    $licenseArgs = @((Join-Path $ScriptDir "scripts\collect_runtime_licenses.py"), $stageDir)
    if (-not [string]::IsNullOrWhiteSpace($MsysPrefix)) {
        $licenseArgs += @("--msys-root", (Split-Path -Parent $MsysPrefix))
        $libheifCatalog = Join-Path $MsysPrefix "share\libheif-lumen-runtime-catalog.json"
        if (Test-Path -LiteralPath $libheifCatalog) {
            $licenseArgs += @("--catalog", $libheifCatalog)
        }
    }
    & python @licenseArgs
    if ($LASTEXITCODE -ne 0) {
        Write-Warning "Runtime license audit is incomplete; packaging will continue. Inspect $stageDir\RUNTIME_DEPENDENCIES.md and set MVPVIEW_RUNTIME_CATALOG to resolve the findings."
    }

    if (Test-Path -LiteralPath $distDir) {
        Remove-Item -LiteralPath $distDir -Recurse -Force
    }
    Copy-Item -LiteralPath $stageDir -Destination $distDir -Recurse

    $versionMatch = Select-String -LiteralPath (Join-Path $ScriptDir "CMakeLists.txt") `
        -Pattern "project\(Lumen VERSION ([0-9.]+)" | Select-Object -First 1
    $version = if ($null -ne $versionMatch) { $versionMatch.Matches[0].Groups[1].Value } else { "unknown" }
    if ($version -eq "unknown") { throw "Could not read the project version from CMakeLists.txt" }
    New-WindowsInstaller -StageDir $stageDir -Version $version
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
    Ensure-SlimLibheif -Msys2Ucrt64 $Msys2Ucrt64
    $BuildDir = Join-Path $ScriptDir "build\windows-msys2-$BuildMode"
    if ($Clean -and (Test-Path -LiteralPath $BuildDir)) {
        Write-Host "Removing build directory: $BuildDir"
        Remove-Item -LiteralPath $BuildDir -Recurse -Force
    }

    $configureArgs = @(
        "-S", $ScriptDir, "-B", $BuildDir, "-G", "Ninja",
        "-DCMAKE_PREFIX_PATH=$Msys2Ucrt64", "-DCMAKE_BUILD_TYPE=$BuildMode"
    )
    # Mirror the CI dependency set (see .github/workflows): even when
    # libtiff/libwebp/dcmtk happen to be installed in this shared MSYS2
    # prefix, their multi-frame codecs and the AVIF encoder compile out so
    # local packages match official releases.
    $configureArgs += @(
        "-DCMAKE_DISABLE_FIND_PACKAGE_TIFF=ON",
        "-DCMAKE_DISABLE_FIND_PACKAGE_WebP=ON",
        "-DCMAKE_DISABLE_FIND_PACKAGE_DCMTK=ON"
    )
    Write-Host "Configuring MSYS2/UCRT64 build: $BuildDir"
    cmake @configureArgs
    if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed with exit code $LASTEXITCODE" }
    cmake --build $BuildDir --parallel $Jobs
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed with exit code $LASTEXITCODE" }

    $executable = Find-ApplicationExecutable -Root $BuildDir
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

cmake --preset $Preset
if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed with exit code $LASTEXITCODE" }
cmake --build --preset $Preset --parallel $Jobs
if ($LASTEXITCODE -ne 0) { throw "CMake build failed with exit code $LASTEXITCODE" }
$executable = Find-ApplicationExecutable -Root $BuildDir
if ($Package) {
    $deployCommand = Get-Command windeployqt.exe -ErrorAction SilentlyContinue
    $qtBin = if ($null -ne $deployCommand) { Split-Path -Parent $deployCommand.Source } else { "" }
    Publish-WindowsPackage -Executable $executable -QtBin $qtBin
} else {
    Write-Host "Development executable: $executable"
    Write-Host "dist\ was not modified."
}
