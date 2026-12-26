Unicode True

!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "nsDialogs.nsh"

!ifndef STAGE_DIR
  !error "STAGE_DIR must point to the deployed application directory"
!endif
!ifndef OUTPUT_FILE
  !error "OUTPUT_FILE must point to the installer to create"
!endif
!ifndef APP_VERSION
  !error "APP_VERSION must contain MAJOR.MINOR.PATCH"
!endif
!ifndef APP_ICON
  !error "APP_ICON must point to the application icon"
!endif

!define APP_NAME "Lumen"
!define APP_PUBLISHER "Lumen"
!define APP_EXE "Lumen.exe"
; Stable upgrade identity: reuse the existing installation and uninstall entry.
!define APP_REGISTRY_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\MVPImageViewer"
!define IMAGE_PROG_ID "Lumen.ImageFile"
!define IMAGE_CAPABILITIES "Software\MvpView\Lumen\Capabilities"

Name "${APP_NAME}"
OutFile "${OUTPUT_FILE}"
InstallDir "$LOCALAPPDATA\Programs\Lumen"
InstallDirRegKey HKCU "${APP_REGISTRY_KEY}" "InstallLocation"
RequestExecutionLevel user
SetCompressor /SOLID lzma
SetCompressorDictSize 64
Icon "${APP_ICON}"
UninstallIcon "${APP_ICON}"
VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey /LANG=1033 "ProductName" "${APP_NAME}"
VIAddVersionKey /LANG=1033 "ProductVersion" "${APP_VERSION}"
VIAddVersionKey /LANG=1033 "FileDescription" "${APP_NAME} installer"
VIAddVersionKey /LANG=1033 "FileVersion" "${APP_VERSION}"
VIAddVersionKey /LANG=1033 "LegalCopyright" "Copyright (c) Lumen contributors"

!define MUI_ABORTWARNING
!define MUI_ICON "${APP_ICON}"
!define MUI_UNICON "${APP_ICON}"
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "$(FinishPageRunText)"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
Page custom ShowInstallOptions
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "SimpChinese"

Var updatePid
Var updateStage
Var updateBackup
Var updateUnsafeTree
Var skipDesktopShortcut
Var skipImageAssociations

LangString FinishPageRunText ${LANG_ENGLISH} "Run ${APP_NAME}"
LangString FinishPageRunText ${LANG_SIMPCHINESE} "运行 ${APP_NAME}"
LangString InstallOptionsTitle ${LANG_ENGLISH} "Installation Options"
LangString InstallOptionsTitle ${LANG_SIMPCHINESE} "安装选项"
LangString InstallOptionsSubtitle ${LANG_ENGLISH} "Choose your preferences before installing ${APP_NAME}."
LangString InstallOptionsSubtitle ${LANG_SIMPCHINESE} "请在安装 ${APP_NAME} 前选择所需选项。"
LangString SkipDesktopShortcut ${LANG_ENGLISH} "Do not create a desktop shortcut"
LangString SkipDesktopShortcut ${LANG_SIMPCHINESE} "不创建桌面快捷方式"
LangString SkipImageAssociations ${LANG_ENGLISH} "Do not add Lumen to Open with for images"
LangString SkipImageAssociations ${LANG_SIMPCHINESE} "不将 Lumen 添加到图片的打开方式"

LangString UpdateRestartFailed ${LANG_ENGLISH} "Lumen could not complete the update. Try opening Lumen from the Start menu."
LangString UpdateRestartFailed ${LANG_SIMPCHINESE} "Lumen 无法完成更新。请尝试从开始菜单打开 Lumen。"
LangString UpdateRestoreFailed ${LANG_ENGLISH} "Lumen could not restore the previous installation. It is available at $updateBackup."
LangString UpdateRestoreFailed ${LANG_SIMPCHINESE} "Lumen 无法还原到原安装位置。旧版本位于 $updateBackup。"

Function ValidateUpdatePid
  Push $0
  Push $1
  Push $2
  StrLen $0 $updatePid
  IntCmp $0 0 pid_invalid pid_invalid
  IntCmp $0 10 0 0 pid_invalid
  StrCpy $1 0
pid_loop:
  IntCmp $1 $0 pid_check_nonzero
  StrCpy $2 $updatePid 1 $1
  StrCmp $2 "0" pid_digit_ok
  StrCmp $2 "1" pid_digit_ok
  StrCmp $2 "2" pid_digit_ok
  StrCmp $2 "3" pid_digit_ok
  StrCmp $2 "4" pid_digit_ok
  StrCmp $2 "5" pid_digit_ok
  StrCmp $2 "6" pid_digit_ok
  StrCmp $2 "7" pid_digit_ok
  StrCmp $2 "8" pid_digit_ok
  StrCmp $2 "9" pid_digit_ok
  Goto pid_invalid
pid_digit_ok:
  IntOp $1 $1 + 1
  Goto pid_loop
pid_check_nonzero:
  IntCmpU $updatePid 0 pid_invalid pid_invalid
  ClearErrors
  Goto pid_done
pid_invalid:
  SetErrors
pid_done:
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

Function .onInit
  StrCpy $skipDesktopShortcut ${BST_UNCHECKED}
  ReadRegDWORD $skipImageAssociations HKCU "${APP_REGISTRY_KEY}" "SkipImageAssociations"
  StrCmp $skipImageAssociations ${BST_CHECKED} +2
    StrCpy $skipImageAssociations ${BST_UNCHECKED}
  ClearErrors
  ${GetParameters} $0
  ${GetOptions} "$0" "/UPDATEPID=" $updatePid
  IfErrors normal_start
  Call ValidateUpdatePid
  IfErrors invalid_install
  SetSilent silent
  # Hold this mutex until the process exits so two updates cannot swap the same directory.
  System::Call 'kernel32::CreateMutexW(p 0, i 0, w "Local\LumenInAppUpdate")p.r1 ?e'
  Pop $2
  StrCmp $1 0 invalid_install
  IntCmp $2 183 invalid_install
  ReadRegStr $INSTDIR HKCU "${APP_REGISTRY_KEY}" "InstallLocation"
  StrLen $0 $INSTDIR
  IntCmp $0 3 invalid_install invalid_install
  IfFileExists "$INSTDIR\${APP_EXE}" normal_start
invalid_install:
  SetErrorLevel 1
  Abort
normal_start:
FunctionEnd

Function ShowInstallOptions
  !insertmacro MUI_HEADER_TEXT "$(InstallOptionsTitle)" "$(InstallOptionsSubtitle)"
  nsDialogs::Create 1018
  Pop $0
  StrCmp $0 error 0 +2
    Abort

  ${NSD_CreateCheckbox} 0 0 100% 12u "$(SkipDesktopShortcut)"
  Pop $0
  ${NSD_SetState} $0 $skipDesktopShortcut
  ${NSD_OnClick} $0 RememberDesktopShortcutOption
  ${NSD_CreateCheckbox} 0 16u 100% 12u "$(SkipImageAssociations)"
  Pop $0
  ${NSD_SetState} $0 $skipImageAssociations
  ${NSD_OnClick} $0 RememberImageAssociationsOption
  nsDialogs::Show
FunctionEnd

Function RememberDesktopShortcutOption
  Pop $0
  ${NSD_GetState} $0 $skipDesktopShortcut
FunctionEnd

Function RememberImageAssociationsOption
  Pop $0
  ${NSD_GetState} $0 $skipImageAssociations
FunctionEnd

!macro ImageExtensions ACTION
  !insertmacro ${ACTION} ".jpg"
  !insertmacro ${ACTION} ".jpeg"
  !insertmacro ${ACTION} ".png"
  !insertmacro ${ACTION} ".apng"
  !insertmacro ${ACTION} ".gif"
  !insertmacro ${ACTION} ".bmp"
  !insertmacro ${ACTION} ".dib"
  !insertmacro ${ACTION} ".tiff"
  !insertmacro ${ACTION} ".tif"
  !insertmacro ${ACTION} ".mpo"
  !insertmacro ${ACTION} ".jxl"
  !insertmacro ${ACTION} ".exr"
  !insertmacro ${ACTION} ".rkraw"
  !insertmacro ${ACTION} ".raw"
  !insertmacro ${ACTION} ".yuv"
  !insertmacro ${ACTION} ".dng"
  !insertmacro ${ACTION} ".cr2"
  !insertmacro ${ACTION} ".cr3"
  !insertmacro ${ACTION} ".crw"
  !insertmacro ${ACTION} ".nef"
  !insertmacro ${ACTION} ".nrw"
  !insertmacro ${ACTION} ".arw"
  !insertmacro ${ACTION} ".sr2"
  !insertmacro ${ACTION} ".srf"
  !insertmacro ${ACTION} ".raf"
  !insertmacro ${ACTION} ".rw2"
  !insertmacro ${ACTION} ".orf"
  !insertmacro ${ACTION} ".pef"
  !insertmacro ${ACTION} ".srw"
  !insertmacro ${ACTION} ".x3f"
  !insertmacro ${ACTION} ".rwl"
!macroend

!macro RegisterExtension EXT
  WriteRegStr HKCU "Software\Classes\${EXT}\OpenWithProgids" "${IMAGE_PROG_ID}" ""
  WriteRegStr HKCU "Software\Classes\Applications\${APP_EXE}\SupportedTypes" "${EXT}" ""
  WriteRegStr HKCU "${IMAGE_CAPABILITIES}\FileAssociations" "${EXT}" "${IMAGE_PROG_ID}"
!macroend

!macro UnregisterExtension EXT
  DeleteRegValue HKCU "Software\Classes\${EXT}\OpenWithProgids" "${IMAGE_PROG_ID}"
  DeleteRegKey /ifempty HKCU "Software\Classes\${EXT}\OpenWithProgids"
  DeleteRegKey /ifempty HKCU "Software\Classes\${EXT}"
!macroend

!macro UnregisterImages
  !insertmacro ImageExtensions UnregisterExtension
  DeleteRegValue HKCU "Software\RegisteredApplications" "${APP_NAME}"
  DeleteRegKey HKCU "${IMAGE_CAPABILITIES}"
  DeleteRegKey /ifempty HKCU "Software\MvpView\Lumen"
  DeleteRegKey HKCU "Software\Classes\${IMAGE_PROG_ID}"
  DeleteRegKey HKCU "Software\Classes\Applications\${APP_EXE}"
!macroend

!macro NotifyAssociationsChanged
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
!macroend

Function UpdateImageAssociations
  StrCmp $skipImageAssociations ${BST_CHECKED} remove_associations
  WriteRegStr HKCU "Software\Classes\${IMAGE_PROG_ID}" "" "Lumen Image"
  WriteRegStr HKCU "Software\Classes\${IMAGE_PROG_ID}\DefaultIcon" "" '"$INSTDIR\${APP_EXE}",0'
  WriteRegStr HKCU "Software\Classes\${IMAGE_PROG_ID}\shell\open\command" "" '"$INSTDIR\${APP_EXE}" --viewer "%1"'
  WriteRegStr HKCU "Software\Classes\Applications\${APP_EXE}" "FriendlyAppName" "${APP_NAME}"
  WriteRegStr HKCU "Software\Classes\Applications\${APP_EXE}\shell\open\command" "" '"$INSTDIR\${APP_EXE}" --viewer "%1"'
  WriteRegStr HKCU "${IMAGE_CAPABILITIES}" "ApplicationName" "${APP_NAME}"
  WriteRegStr HKCU "${IMAGE_CAPABILITIES}" "ApplicationDescription" "Full-screen image viewer"
  WriteRegStr HKCU "${IMAGE_CAPABILITIES}" "ApplicationIcon" '"$INSTDIR\${APP_EXE}",0'
  WriteRegStr HKCU "Software\RegisteredApplications" "${APP_NAME}" "${IMAGE_CAPABILITIES}"
  !insertmacro ImageExtensions RegisterExtension
  Goto done
remove_associations:
  !insertmacro UnregisterImages
done:
  !insertmacro NotifyAssociationsChanged
FunctionEnd

Function ExtractApplication
  File /r "${STAGE_DIR}\*.*"
FunctionEnd

Function CheckUpdateTree
  Exch $0
  Push $1
  Push $2
  Push $3
  # Avoid copying or recursively removing junctions and other reparse points.
  System::Call 'kernel32::GetFileAttributesW(w r0)i.r3'
  IntCmp $3 -1 unsafe_tree
  IntOp $2 $3 & 0x0400
  StrCmp $2 0 0 unsafe_tree
  IntOp $2 $3 & 0x0010
  StrCmp $2 0 tree_done
  ClearErrors
  FindFirst $1 $2 "$0\*"
  IfErrors tree_done
tree_entry:
  StrCmp $2 "." next_entry
  StrCmp $2 ".." next_entry
  Push "$0\$2"
  Call CheckUpdateTree
  StrCmp $updateUnsafeTree 1 tree_close
next_entry:
  ClearErrors
  FindNext $1 $2
  IfErrors tree_close tree_entry
tree_close:
  FindClose $1
  Goto tree_done
unsafe_tree:
  StrCpy $updateUnsafeTree 1
tree_done:
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

Function InstallLumenUpdate
  # Let the running instance exit before replacing any files.
  SetOutPath "$TEMP"
  StrCpy $0 $updatePid
  System::Call 'kernel32::OpenProcess(i 0x00100000, i 0, i r0)p.r1'
  StrCmp $1 0 stage_update
  System::Call 'kernel32::WaitForSingleObject(p r1, i 60000)i.r2'
  System::Call 'kernel32::CloseHandle(p r1)'
  StrCmp $2 0 stage_update
  SetErrorLevel 1
  MessageBox MB_OK|MB_ICONSTOP "$(UpdateRestartFailed)"
  Return

stage_update:
  StrCpy $updateUnsafeTree 0
  Push "$INSTDIR"
  Call CheckUpdateTree
  StrCmp $updateUnsafeTree 1 update_failed
  # Stage beside the current installation so both renames stay on the same volume.
  # Extract only the clean new release payload instead of copying obsolete DLLs from $INSTDIR.
  ClearErrors
  ${GetParent} "$INSTDIR" $0
  StrCmp $0 "" update_failed
  System::Call 'kernel32::GetFileAttributesW(w r0)i.r3'
  IntCmp $3 -1 update_failed
  IntOp $2 $3 & 0x0400
  StrCmp $2 0 0 update_failed
  GetTempFileName $updateStage "$0"
  IfErrors update_failed
  GetTempFileName $updateBackup "$0"
  IfErrors update_failed
  Delete "$updateStage"
  CreateDirectory "$updateStage"
  IfErrors update_failed
  SetOutPath "$updateStage"
  Call ExtractApplication
  IfErrors update_failed
  WriteUninstaller "$updateStage\Uninstall.exe"
  IfErrors update_failed
  # Re-verify $INSTDIR immediately before swapping to close reparse-point TOCTOU windows.
  StrCpy $updateUnsafeTree 0
  Push "$INSTDIR"
  Call CheckUpdateTree
  StrCmp $updateUnsafeTree 1 update_failed
  SetOutPath "$TEMP"
  Delete "$updateBackup"
  Rename "$INSTDIR" "$updateBackup"
  IfErrors update_failed
  Rename "$updateStage" "$INSTDIR"
  IfErrors restore_backup

  SetOutPath "$INSTDIR"
  Call UpdateImageAssociations
  Exec '"$INSTDIR\${APP_EXE}"'
  IfErrors restore_after_launch_failure
  WriteRegStr HKCU "${APP_REGISTRY_KEY}" "DisplayVersion" "${APP_VERSION}"
  SetOutPath "$TEMP"
  StrCpy $updateUnsafeTree 0
  Push "$updateBackup"
  Call CheckUpdateTree
  StrCmp $updateUnsafeTree 1 +2
    RMDir /r "$updateBackup"
  Return

restore_after_launch_failure:
  SetOutPath "$TEMP"
  ClearErrors
  Rename "$INSTDIR" "$updateStage"
  IfErrors restore_failed
restore_backup:
  ClearErrors
  Rename "$updateBackup" "$INSTDIR"
  IfErrors restore_failed
  StrCpy $updateBackup ""
  Goto update_failed

restore_failed:
  SetErrorLevel 1
  MessageBox MB_OK|MB_ICONSTOP "$(UpdateRestoreFailed)"
  Return

update_failed:
  SetOutPath "$TEMP"
  StrCmp $updateStage "" +3
    Delete "$updateStage"
    RMDir /r "$updateStage"
  StrCmp $updateBackup "" +2
    Delete "$updateBackup"
  SetErrorLevel 1
  ClearErrors
  SetOutPath "$INSTDIR"
  Exec '"$INSTDIR\${APP_EXE}"'
  IfErrors 0 +2
    MessageBox MB_OK|MB_ICONSTOP "$(UpdateRestartFailed)"
FunctionEnd

Section "Install" SEC_INSTALL
  StrCmp $updatePid "" normal_install
  Call InstallLumenUpdate
  Goto install_done

normal_install:
  SetOutPath "$INSTDIR"
  Call ExtractApplication

  ; Remove only obsolete artifacts from the previous product name.
  Delete "$INSTDIR\MVPImageViewer.exe"
  Delete "$SMPROGRAMS\MVP Image Viewer\MVP Image Viewer.lnk"
  Delete "$SMPROGRAMS\MVP Image Viewer\Uninstall MVP Image Viewer.lnk"
  RMDir "$SMPROGRAMS\MVP Image Viewer"

  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateDirectory "$SMPROGRAMS\Lumen"
  CreateShortcut "$SMPROGRAMS\Lumen\Lumen.lnk" "$INSTDIR\${APP_EXE}"
  CreateShortcut "$SMPROGRAMS\Lumen\Uninstall Lumen.lnk" "$INSTDIR\Uninstall.exe"
  StrCmp $skipDesktopShortcut ${BST_CHECKED} +2
    CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}"

  WriteRegStr HKCU "${APP_REGISTRY_KEY}" "DisplayName" "${APP_NAME}"
  WriteRegStr HKCU "${APP_REGISTRY_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE},0"
  WriteRegStr HKCU "${APP_REGISTRY_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "${APP_REGISTRY_KEY}" "Publisher" "${APP_PUBLISHER}"
  WriteRegStr HKCU "${APP_REGISTRY_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${APP_REGISTRY_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${APP_REGISTRY_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${APP_REGISTRY_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${APP_REGISTRY_KEY}" "NoRepair" 1
  WriteRegDWORD HKCU "${APP_REGISTRY_KEY}" "SkipImageAssociations" $skipImageAssociations
  Call UpdateImageAssociations
install_done:
SectionEnd

Function un.IsSafeManifestPath
  Exch $0
  Push $1
  Push $2
  Push $3
  StrLen $1 $0
  IntCmp $1 0 unsafe unsafe
  StrCpy $2 $0 1 0
  StrCmp $2 "\" unsafe
  StrCmp $2 "/" unsafe
  StrCpy $3 0
check_char:
  IntCmp $3 $1 safe
  StrCpy $2 $0 1 $3
  StrCmp $2 ":" unsafe
  StrCmp $2 "/" unsafe
  StrCpy $2 $0 2 $3
  StrCmp $2 ".." unsafe
  IntOp $3 $3 + 1
  Goto check_char
safe:
  StrCpy $0 "1"
  Goto done
unsafe:
  StrCpy $0 "0"
done:
  Pop $3
  Pop $2
  Pop $1
  Exch $0
FunctionEnd

Function un.TrimLineEnding
  Exch $0
  Push $1
  Push $2
trim_loop:
  StrLen $1 $0
  IntCmp $1 0 trim_done trim_done
  IntOp $1 $1 - 1
  StrCpy $2 $0 1 $1
  StrCmp $2 "$\r" trim_chop
  StrCmp $2 "$\n" trim_chop
  Goto trim_done
trim_chop:
  StrCpy $0 $0 $1
  Goto trim_loop
trim_done:
  Pop $2
  Pop $1
  Exch $0
FunctionEnd

Function un.UninstallManagedFiles
  ClearErrors
  FileOpen $0 "$INSTDIR\install-manifest.txt" r
  IfErrors fallback_uninstall
read_loop:
  ClearErrors
  FileRead $0 $1
  IfErrors read_done
  Push $1
  Call un.TrimLineEnding
  Pop $1
  StrCpy $2 $1 2
  StrCpy $3 $1 "" 2
  Push $3
  Call un.IsSafeManifestPath
  Pop $4
  StrCmp $4 "1" 0 read_loop
  StrCmp $2 "F|" 0 check_dir_entry
    Delete "$INSTDIR\$3"
    Goto read_loop
check_dir_entry:
  StrCmp $2 "D|" 0 read_loop
    RMDir "$INSTDIR\$3"
    Goto read_loop
read_done:
  FileClose $0
  Delete "$INSTDIR\install-manifest.txt"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Return

fallback_uninstall:
  ; Safe fallback when uninstalling an older version without install-manifest.txt:
  ; remove only known Lumen payload files and empty runtime folders, never RMDir /r $INSTDIR.
  Delete "$INSTDIR\${APP_EXE}"
  Delete "$INSTDIR\MVPImageViewer.exe"
  Delete "$INSTDIR\mvpview_crash_handler.exe"
  Delete "$INSTDIR\qt.conf"
  Delete "$INSTDIR\Uninstall.exe"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\LICENSE.txt"
  Delete "$INSTDIR\NOTICE"
  Delete "$INSTDIR\NOTICE.txt"
  Delete "$INSTDIR\THIRD_PARTY_NOTICES.txt"
  Delete "$INSTDIR\*.dll"
  RMDir "$INSTDIR\platforms"
  RMDir "$INSTDIR\imageformats"
  RMDir "$INSTDIR\iconengines"
  RMDir "$INSTDIR\styles"
  RMDir "$INSTDIR\tls"
  RMDir "$INSTDIR\networkinformation"
  RMDir "$INSTDIR\generic"
  RMDir "$INSTDIR\licenses"
  RMDir "$INSTDIR\qml"
  RMDir "$INSTDIR"
FunctionEnd

Section "Uninstall"
  !insertmacro UnregisterImages
  !insertmacro NotifyAssociationsChanged
  Delete "$DESKTOP\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\Lumen\Lumen.lnk"
  Delete "$SMPROGRAMS\Lumen\Uninstall Lumen.lnk"
  RMDir "$SMPROGRAMS\Lumen"
  DeleteRegKey HKCU "${APP_REGISTRY_KEY}"
  Call un.UninstallManagedFiles
SectionEnd
