; Swooframe-Native Windows x64 Installer Script (C++20 + Qt 6 Native Edition, NSIS 3 Modern UI 2)
Unicode True
ManifestDPIAware true

!ifndef APP_NAME
  !define APP_NAME "Swooframe"
!endif
!ifndef APP_VERSION
  !define APP_VERSION "3.0.2"
!endif
!ifndef APP_PUBLISHER
  !define APP_PUBLISHER "Swooframe Contributors"
!endif
!ifndef APP_EXE
  !define APP_EXE "Swooframe.exe"
!endif
!ifndef DIST_SOURCE_DIR
  !define DIST_SOURCE_DIR "..\dist\Swooframe"
!endif
!ifndef OUTPUT_INSTALLER
  !define OUTPUT_INSTALLER "..\dist\Swooframe-Setup-${APP_VERSION}-x64.exe"
!endif

!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}"
!define RUN_KEY "Software\Microsoft\Windows\CurrentVersion\Run"

Name "${APP_NAME} ${APP_VERSION}"
OutFile "${OUTPUT_INSTALLER}"
InstallDir "$LOCALAPPDATA\Programs\${APP_NAME}"
InstallDirRegKey HKCU "${UNINST_KEY}" "InstallLocation"
RequestExecutionLevel user
SetCompressor /SOLID lzma
SetCompressorDictSize 64

!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!include "Sections.nsh"

!define MUI_ABORTWARNING
!define MUI_ICON "..\assets\icons\swooframe.ico"
!define MUI_UNICON "..\assets\icons\swooframe.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_PARAMETERS "--tray"
!include "setup_pages.nsh"

; Uninstaller Pages
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

; Languages
!insertmacro MUI_LANGUAGE "SimpChinese"
!insertmacro MUI_LANGUAGE "English"

LangString RequestAppExit ${LANG_SIMPCHINESE} "此目录下的旧版程序正在运行。请先保存正在编辑的内容并结束录屏。$\r$\n$\r$\n是否允许安装程序请求它正常退出并继续安装？选择“否”可手动从托盘退出。"
LangString RequestAppExit ${LANG_ENGLISH} "The installed app is running in this folder. Save your work and finish any recording first.$\r$\n$\r$\nAllow setup to ask it to exit and continue installation? Choose No to exit manually from the tray."
LangString ExistingInstallBusy ${LANG_SIMPCHINESE} "原程序尚未退出，或安装目录不可写。请从托盘退出 Swooframe 并确认目录可写，然后点击“重试”继续安装。"
LangString ExistingInstallBusy ${LANG_ENGLISH} "The installed app is still running or the installation folder is not writable. Exit Swooframe from the tray, check folder permissions, then click Retry to continue."

VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "ProductName" "衔帧 ${APP_NAME}"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "CompanyName" "${APP_PUBLISHER}"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "FileDescription" "衔帧 ${APP_NAME} 安装程序"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "FileVersion" "${APP_VERSION}.0"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "ProductVersion" "${APP_VERSION}"
VIAddVersionKey /LANG=${LANG_SIMPCHINESE} "LegalCopyright" "MIT License"

Var PortableTestMode
Var DetectedAutorun
Var UpdatePid

!include "legacy_install.nsh"
!include "update_transaction.nsh"
!include "close_running_app.nsh"

; Inspect settings.json ($R3) for `"run_after_boot": true` or `"run_after_boot":true`
Function CheckSettingsFileAutorun
  IfFileExists "$R3" 0 check_done
  ClearErrors
  FileOpen $R4 "$R3" r
  IfErrors check_done
  read_loop:
    FileRead $R4 $R5
    IfErrors close_file
    StrCpy $R6 '"run_after_boot"'
    Call LineContainsNeedle
    ${If} $R7 == "1"
      StrCpy $R6 'true'
      Call LineContainsNeedle
      ${If} $R7 == "1"
        StrCpy $DetectedAutorun "1"
      ${EndIf}
      Goto close_file
    ${EndIf}
    Goto read_loop
  close_file:
    FileClose $R4
  check_done:
FunctionEnd

Function LineContainsNeedle
  Push $0
  Push $1
  Push $2
  Push $3
  StrCpy $R7 "0"
  StrLen $2 $R5
  StrLen $3 $R6
  ${If} $3 == 0
    Goto needle_done
  ${EndIf}
  ${If} $2 < $3
    Goto needle_done
  ${EndIf}
  IntOp $2 $2 - $3
  StrCpy $0 0
  needle_loop:
    ${If} $0 > $2
      Goto needle_done
    ${EndIf}
    StrCpy $1 $R5 $3 $0
    ${If} $1 == $R6
      StrCpy $R7 "1"
      Goto needle_done
    ${EndIf}
    IntOp $0 $0 + 1
    Goto needle_loop
  needle_done:
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

Section "!${APP_NAME} 原生主程序 (必选)" SecCore
  SectionIn RO
  Call DetectInstalledExecutable

  ${If} $UpdatePid > 0
    System::Call 'kernel32::OpenProcess(i 0x00100000, i 0, i $UpdatePid) p .r0 ?e'
    Pop $1
    ${If} $0 != 0
      System::Call 'kernel32::WaitForSingleObject(p r0, i 120000) i .r1'
      System::Call 'kernel32::CloseHandle(p r0)'
      ${If} $1 != 0
        SetErrorLevel 2
        Abort
      ${EndIf}
    ${ElseIf} $1 != 87
      SetErrorLevel 2
      Abort
    ${EndIf}
    Call PrepareAppUpdate
  ${ElseIf} ${FileExists} "$INSTDIR\$PreviousExe"
    Call WaitForWritableInstallation
    Call PrepareAppUpdate
  ${EndIf}

  ClearErrors
  SetOutPath "$INSTDIR"
  File /r "${DIST_SOURCE_DIR}\*.*"

  ${If} $UpdatePrepared == 1
    ${If} ${Errors}
      Call RestoreAppUpdate
      Abort
    ${EndIf}
    SetOutPath "$INSTDIR"
    Call CheckUpdatedStartup
    ${If} $2 != 1
      Call RestoreAppUpdate
      Abort
    ${EndIf}
    StrCpy $UpdatePrepared 0
    Delete "$INSTDIR\.swooframe-update-failed"
    ; Only a successful startup may publish this one-shot receipt.
    Rename "$UpdateBackup\healthy" "$INSTDIR\.swooframe-update-complete"
    RMDir /r "$UpdateBackup"
  ${EndIf}

  WriteUninstaller "$INSTDIR\Uninstall.exe"

  ${If} $PortableTestMode == "0"
    CreateDirectory "$SMPROGRAMS\${APP_NAME}"
    CreateShortcut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "--tray" "$INSTDIR\${APP_EXE}" 0
    CreateShortcut "$SMPROGRAMS\${APP_NAME}\卸载 ${APP_NAME}.lnk" "$INSTDIR\Uninstall.exe" "" "$INSTDIR\Uninstall.exe" 0

    WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "衔帧 ${APP_NAME}"
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE},0"
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${APP_VERSION}"
    WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "${APP_PUBLISHER}"
    WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" "$\"$INSTDIR\Uninstall.exe$\""
    WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" "$\"$INSTDIR\Uninstall.exe$\" /S"
    WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1

    ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
    IntFmt $0 "0x%08X" $0
    WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" "$0"
    Call CommitPreviousInstallation
  ${EndIf}
SectionEnd

Section "创建桌面快捷方式" SecDesktop
  ${If} $PortableTestMode == "0"
  ${AndIf} $UpdatePid == 0
    CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "--tray" "$INSTDIR\${APP_EXE}" 0
  ${EndIf}
SectionEnd

Section /o "开机自动启动" SecAutorun
  ; Bidirectional sync with HKCU\...\Run and settings.json runs in -SyncAutorun below
SectionEnd

Section -SyncAutorun
  ${If} $UpdatePid > 0
    Return
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecAutorun}
    ${If} $PortableTestMode == "0"
      WriteRegStr HKCU "${RUN_KEY}" "${APP_NAME}" "$\"$INSTDIR\${APP_EXE}$\" --tray"
      nsExec::ExecToStack '"$INSTDIR\${APP_EXE}" --internal-sync-installer-autorun 1'
      Pop $0
      Pop $1
    ${Else}
      FileOpen $R9 "$INSTDIR\portable.flag" w
      FileClose $R9
      nsExec::ExecToStack '"$INSTDIR\${APP_EXE}" --internal-sync-installer-autorun 1 --no-registry'
      Pop $0
      Pop $1
    ${EndIf}
  ${Else}
    ${If} $PortableTestMode == "0"
      DeleteRegValue HKCU "${RUN_KEY}" "${APP_NAME}"
      nsExec::ExecToStack '"$INSTDIR\${APP_EXE}" --internal-sync-installer-autorun 0'
      Pop $0
      Pop $1
    ${Else}
      FileOpen $R9 "$INSTDIR\portable.flag" w
      FileClose $R9
      nsExec::ExecToStack '"$INSTDIR\${APP_EXE}" --internal-sync-installer-autorun 0 --no-registry'
      Pop $0
      Pop $1
    ${EndIf}
  ${EndIf}
SectionEnd

Function .onInit
  StrCpy $PortableTestMode "0"
  StrCpy $DetectedAutorun "0"
  ${GetParameters} $R0
  StrCpy $UpdatePid "0"
  StrCpy $UpdatePrepared "0"

  Call VerifyStagedSha256
  ; The UI plug-in is loaded only by interactive page callbacks.

  ClearErrors
  ${GetOptions} $R0 "/UPDATE=" $R1
  ${IfNot} ${Errors}
    IntOp $UpdatePid $R1 + 0
  ${EndIf}

  ClearErrors
  ${GetOptions} $R0 "/PORTABLETEST" $R1
  ${IfNot} ${Errors}
    StrCpy $PortableTestMode "1"
  ${EndIf}
  Call FindPreviousInstallation
  ${If} $UpdatePid > 0
    Return
  ${EndIf}

  ClearErrors
  ${GetOptions} $R0 "/AUTORUN=" $R1
  ${IfNot} ${Errors}
    ${If} $R1 == "1"
      !insertmacro SelectSection ${SecAutorun}
    ${Else}
      !insertmacro UnselectSection ${SecAutorun}
    ${EndIf}
    Return
  ${EndIf}

  ; Upgrade auto-detection: pre-check SecAutorun when prior installation had autorun enabled
  ${If} $INSTDIR != ""
    IfFileExists "$INSTDIR\portable.flag" check_portable_cfg 0
    IfFileExists "$INSTDIR\portable.txt" check_portable_cfg check_normal_cfg
    check_portable_cfg:
      StrCpy $R3 "$INSTDIR\data\settings.json"
      Call CheckSettingsFileAutorun
      Goto apply_detected_autorun
  ${EndIf}

  check_normal_cfg:
  ${If} $PortableTestMode == "0"
    ReadRegStr $R2 HKCU "${RUN_KEY}" "${APP_NAME}"
    ${If} $R2 == ""
    ${AndIf} $PreviousLocation == $INSTDIR
      ReadRegStr $R2 HKCU "${RUN_KEY}" "${PREVIOUS_NAME}"
    ${EndIf}
    ${If} $R2 != ""
      StrCpy $DetectedAutorun "1"
    ${EndIf}
    ${If} $DetectedAutorun == "0"
      StrCpy $R3 "$LOCALAPPDATA\${APP_NAME}\data\settings.json"
      ${IfNot} ${FileExists} "$LOCALAPPDATA\${APP_NAME}\data\*.*"
        StrCpy $R3 "$LOCALAPPDATA\${PREVIOUS_NAME}\data\settings.json"
      ${EndIf}
      Call CheckSettingsFileAutorun
    ${EndIf}
  ${EndIf}

  apply_detected_autorun:
  ${If} $DetectedAutorun == "1"
    !insertmacro SelectSection ${SecAutorun}
  ${EndIf}
FunctionEnd

!insertmacro SetupPageCallbacks

Section "Uninstall"
  nsExec::ExecToStack 'taskkill /F /T /IM "${APP_EXE}"'
  Pop $0
  Pop $1

  Delete "$DESKTOP\${APP_NAME}.lnk"
  RMDir /r "$SMPROGRAMS\${APP_NAME}"
  DeleteRegValue HKCU "${RUN_KEY}" "${APP_NAME}"
  DeleteRegKey HKCU "Software\Classes\*\shell\Swooframe"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.jpg\shell\Swooframe"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.jpeg\shell\Swooframe"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.png\shell\Swooframe"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.gif\shell\Swooframe"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.bmp\shell\Swooframe"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.webp\shell\Swooframe"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.ico\shell\Swooframe"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.tiff\shell\Swooframe"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.tif\shell\Swooframe"
  DeleteRegKey HKCU "Software\Classes\SystemFileAssociations\.apng\shell\Swooframe"
  DeleteRegKey HKCU "${UNINST_KEY}"

  ; Remove managed native binaries & plugins while leaving user %LOCALAPPDATA%\Swooframe\data intact
  RMDir /r "$INSTDIR\platforms"
  RMDir /r "$INSTDIR\imageformats"
  RMDir /r "$INSTDIR\iconengines"
  RMDir /r "$INSTDIR\styles"
  RMDir /r "$INSTDIR\printsupport"
  RMDir /r "$INSTDIR\sqldrivers"
  RMDir /r "$INSTDIR\tls"
  RMDir /r "$INSTDIR\models"
  RMDir /r "$INSTDIR\licenses"
  RMDir /r "$INSTDIR\_internal"
  Delete "$INSTDIR\*.dll"
  Delete "$INSTDIR\${APP_EXE}"
  Delete "$INSTDIR\.swooframe-update-complete"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
SectionEnd
