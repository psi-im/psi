Unicode true
RequestExecutionLevel user
ManifestDPIAware true
SetCompressor /SOLID lzma

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
!include "WinVer.nsh"

ManifestSupportedOS Win10
!define REQUIRED_OS "Windows 10 or newer"

!ifndef APP_VERSION
  !define APP_VERSION "development"
!endif
!ifndef APP_VERSION_NUMERIC
  !define APP_VERSION_NUMERIC "0.0.0.0"
!endif
!ifndef SOURCE_DIR
  !error "SOURCE_DIR must point to the staged Psi runtime tree"
!endif
!ifndef UNINSTALL_MANIFEST
  !error "UNINSTALL_MANIFEST must point to generated uninstall commands"
!endif
!ifndef OUTPUT_FILE
  !define OUTPUT_FILE "psi-win64-setup.exe"
!endif
!ifndef APP_ICON
  !error "APP_ICON must point to the Psi .ico file"
!endif
!ifndef LICENSE_FILE
  !error "LICENSE_FILE must point to the Psi license text"
!endif

!ifdef PSI_PLUS
  !define APP_NAME "Psi+"
  !define APP_EXE "psi-plus.exe"
!else
  !define APP_NAME "Psi"
  !define APP_EXE "psi.exe"
!endif
!define APP_PUBLISHER "Psi Team"
!define APP_URL "https://psi-im.org/"
!define APP_REGKEY "Software\psi-im.org\${APP_NAME}"
!define APP_UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}"

!include "xmpp-handler.nsh"

Name "${APP_NAME} ${APP_VERSION}"
OutFile "${OUTPUT_FILE}"
InstallDir "$LOCALAPPDATA\Programs\${APP_NAME}"
BrandingText "${APP_NAME} XMPP Client"

VIProductVersion "${APP_VERSION_NUMERIC}"
VIFileVersion "${APP_VERSION_NUMERIC}"
VIAddVersionKey /LANG=1033 "ProductName" "${APP_NAME}"
VIAddVersionKey /LANG=1033 "ProductVersion" "${APP_VERSION}"
VIAddVersionKey /LANG=1033 "FileVersion" "${APP_VERSION}"
VIAddVersionKey /LANG=1033 "CompanyName" "${APP_PUBLISHER}"
VIAddVersionKey /LANG=1033 "FileDescription" "${APP_NAME} x64 Installer"
VIAddVersionKey /LANG=1033 "LegalCopyright" "GNU GPL v2 or later"

!define MUI_ABORTWARNING
!define MUI_ICON "${APP_ICON}"
!define MUI_UNICON "${APP_ICON}"
!define MUI_FINISHPAGE_RUN "$INSTDIR\PsiLauncher.exe"
!define MUI_FINISHPAGE_LINK "Visit the Psi website"
!define MUI_FINISHPAGE_LINK_LOCATION "${APP_URL}"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${LICENSE_FILE}"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_UNPAGE_FINISH

!insertmacro MUI_LANGUAGE "English"

Section "${APP_NAME}" SecPsi
  SectionIn RO
  SetShellVarContext current
  SetRegView 64

  IfFileExists "$INSTDIR\*.*" 0 versioned_install
    MessageBox MB_OK|MB_ICONSTOP "Choose an empty directory for the versioned Psi installation."
    Abort
versioned_install:
  SetOutPath "$INSTDIR"
  File /r "${SOURCE_DIR}\*"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  WriteRegStr HKCU "${APP_REGKEY}" "InstallLocation" "$INSTDIR"
  !insertmacro RegisterXmpp HKCU PsiLauncher.exe
  WriteRegStr HKCU "${APP_REGKEY}" "Version" "${APP_VERSION}"

  WriteRegStr HKCU "${APP_UNINSTALL_KEY}" "DisplayName" "${APP_NAME}"
  WriteRegStr HKCU "${APP_UNINSTALL_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "${APP_UNINSTALL_KEY}" "Publisher" "${APP_PUBLISHER}"
  WriteRegStr HKCU "${APP_UNINSTALL_KEY}" "URLInfoAbout" "${APP_URL}"
  WriteRegStr HKCU "${APP_UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${APP_UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\PsiLauncher.exe"
  WriteRegStr HKCU "${APP_UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${APP_UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${APP_UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${APP_UNINSTALL_KEY}" "NoRepair" 1

  CreateDirectory "$SMPROGRAMS\${APP_NAME}"
  CreateShortcut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\PsiLauncher.exe"
  ExecWait '"$INSTDIR\PsiLauncher.exe" --set-shortcut-app-id "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk"' $0
  ${If} $0 != 0
    MessageBox MB_OK|MB_ICONSTOP "Cannot set Psi Start menu shortcut identity."
    Abort
  ${EndIf}
  CreateShortcut "$SMPROGRAMS\${APP_NAME}\Uninstall ${APP_NAME}.lnk" "$INSTDIR\uninstall.exe"
SectionEnd

Section /o "Desktop shortcut" SecDesktop
  SetShellVarContext current
  CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\PsiLauncher.exe"
  ExecWait '"$INSTDIR\PsiLauncher.exe" --set-shortcut-app-id "$DESKTOP\${APP_NAME}.lnk"' $0
  ${If} $0 != 0
    MessageBox MB_OK|MB_ICONSTOP "Cannot set Psi shortcut identity."
    Abort
  ${EndIf}
SectionEnd

Section /o "Start ${APP_NAME} with Windows" SecAutostart
  SetShellVarContext current
  CreateShortcut "$SMSTARTUP\${APP_NAME}.lnk" "$INSTDIR\PsiLauncher.exe"
  ExecWait '"$INSTDIR\PsiLauncher.exe" --set-shortcut-app-id "$SMSTARTUP\${APP_NAME}.lnk"' $0
  ${If} $0 != 0
    MessageBox MB_OK|MB_ICONSTOP "Cannot set Psi shortcut identity."
    Abort
  ${EndIf}
  SetShellVarContext current
SectionEnd

Section "Uninstall"
  SetShellVarContext current
  SetRegView 64

  Delete "$DESKTOP\${APP_NAME}.lnk"
  SetShellVarContext current
  Delete "$SMSTARTUP\${APP_NAME}.lnk"
  SetShellVarContext current

  Delete "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\${APP_NAME}\Uninstall ${APP_NAME}.lnk"
  RMDir "$SMPROGRAMS\${APP_NAME}"

  !include "${UNINSTALL_MANIFEST}"
  RMDir /r "$INSTDIR\versions"
  RMDir /r "$INSTDIR\staging"
  Delete "$INSTDIR\current.version"
  Delete "$INSTDIR\previous.version"
  Delete "$INSTDIR\skipped.version"
  Delete "$INSTDIR\failed.version"
  Delete "$INSTDIR\update.lock"
  Delete "$INSTDIR\switch.lock"
  Delete "$INSTDIR\pending.version"
  Delete "$INSTDIR\pending.version.new"
  Delete "$INSTDIR\current.version.new"
  Delete "$INSTDIR\previous.version.new"
  Delete "$INSTDIR\failed.version.new"

  !insertmacro UnregisterXmpp HKCU PsiLauncher.exe
  DeleteRegKey HKCU "${APP_UNINSTALL_KEY}"
  DeleteRegKey HKCU "${APP_REGKEY}"

  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
SectionEnd

Function CheckPsiNotRunning
  Push $0
  Push $1
check_again:
  nsExec::ExecToStack 'cmd /C tasklist /NH | findstr /I /R /C:"^${APP_EXE} " /C:"^PsiUpdater.exe " >NUL'
  Pop $0
  Pop $1
  ${If} $0 == 0
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION \
      "Psi is running. Exit Psi before continuing." \
      IDRETRY check_again IDCANCEL cancel_install
  ${EndIf}
  Pop $1
  Pop $0
  Return
cancel_install:
  Pop $1
  Pop $0
  Abort
FunctionEnd

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_OK|MB_ICONSTOP "This package contains only the 64-bit build of Psi."
    Abort
  ${EndIf}

  ${IfNot} ${AtLeastWin10}
    MessageBox MB_OK|MB_ICONSTOP "This Psi package requires ${REQUIRED_OS}. Use the legacy Windows 7 package on older systems."
    Abort
  ${EndIf}

  SetRegView 64
  SetShellVarContext current
  Call CheckPsiNotRunning
  ReadRegStr $0 HKCU "${APP_REGKEY}" "InstallLocation"
  ${If} $0 != ""
    IfFileExists "$0\current.version" 0 +2
      StrCpy $INSTDIR $0
  ${EndIf}

  IfFileExists "$INSTDIR\current.version" 0 no_previous_install
  IfFileExists "$INSTDIR\uninstall.exe" 0 no_previous_install
  MessageBox MB_YESNO|MB_ICONQUESTION \
    "An existing Psi installation was found. Remove it before installing ${APP_VERSION}?" \
    IDYES remove_previous IDNO cancel_upgrade
remove_previous:
  ExecWait '"$INSTDIR\uninstall.exe" /S _?=$INSTDIR' $0
  ${If} $0 != 0
    MessageBox MB_OK|MB_ICONSTOP "The previous Psi installation could not be removed (exit code $0)."
    Abort
  ${EndIf}
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Goto no_previous_install
cancel_upgrade:
  Abort
no_previous_install:
FunctionEnd

Function un.onInit
  SetRegView 64
  SetShellVarContext current
  Call un.CheckPsiNotRunning
FunctionEnd

Function un.CheckPsiNotRunning
  Push $0
  Push $1
un_check_again:
  nsExec::ExecToStack 'cmd /C tasklist /NH | findstr /I /R /C:"^${APP_EXE} " /C:"^PsiUpdater.exe " >NUL'
  Pop $0
  Pop $1
  ${If} $0 == 0
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION \
      "Psi is running. Exit Psi before uninstalling." \
      IDRETRY un_check_again IDCANCEL un_cancel
  ${EndIf}
  Pop $1
  Pop $0
  Return
un_cancel:
  Pop $1
  Pop $0
  Abort
FunctionEnd
