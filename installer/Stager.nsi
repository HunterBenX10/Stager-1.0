; Stager installer (NSIS 3). Build: makensis installer/Stager.nsi  (after bin\Stager.exe is built)
Unicode true
SetCompressor /SOLID lzma

!define APP_NAME     "Stager"
!ifndef APP_VERSION
  !define APP_VERSION "1.0"
!endif
!define PUBLISHER    "Ben"
!define UNINST_KEY   "Software\Microsoft\Windows\CurrentVersion\Uninstall\Stager"

!include "MUI2.nsh"
!include "x64.nsh"

Name "${APP_NAME} ${APP_VERSION}"
OutFile "Stager-${APP_VERSION}-Setup.exe"
InstallDir "$PROGRAMFILES64\${APP_NAME}"
InstallDirRegKey HKLM "Software\${APP_NAME}" "InstallDir"
RequestExecutionLevel admin
BrandingText "${APP_NAME} ${APP_VERSION}"

VIProductVersion "${APP_VERSION}.0.0"
VIAddVersionKey "ProductName" "${APP_NAME}"
VIAddVersionKey "CompanyName" "${PUBLISHER}"
VIAddVersionKey "FileDescription" "${APP_NAME} Setup"
VIAddVersionKey "FileVersion" "${APP_VERSION}"
VIAddVersionKey "LegalCopyright" "Copyright (c) 2026 ${PUBLISHER}"

!define MUI_ICON "..\assets\stage.ico"
!define MUI_UNICON "..\assets\stage.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\Stager.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Launch Stager"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Stager needs 64-bit Windows 10 or newer."
    Abort
  ${EndIf}
  SetRegView 64
FunctionEnd

Section "Stager (required)" SecApp
  SectionIn RO
  SetOutPath "$INSTDIR"
  File "..\bin\Stager.exe"
  SetOutPath "$INSTDIR\samples"
  File "..\bin\samples\Jigsaw.fbx"
  File "..\bin\samples\uv_grid.png"

  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "Software\${APP_NAME}" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "${APP_NAME}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "${PUBLISHER}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\Stager.exe"
  WriteRegStr HKLM "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "EstimatedSize" 20000

  CreateShortcut "$SMPROGRAMS\${APP_NAME}.lnk" "$INSTDIR\Stager.exe"
SectionEnd

Section "Desktop shortcut" SecDesktop
  CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\Stager.exe"
SectionEnd

Section "Open .stage / .stager files with Stager" SecAssoc
  WriteRegStr HKLM "Software\Classes\.stage" "" "Stager.Stage"
  WriteRegStr HKLM "Software\Classes\.stager" "" "Stager.Stage"
  WriteRegStr HKLM "Software\Classes\Stager.Stage" "" "Stager scene"
  WriteRegStr HKLM "Software\Classes\Stager.Stage\DefaultIcon" "" "$INSTDIR\Stager.exe,0"
  WriteRegStr HKLM "Software\Classes\Stager.Stage\shell\open\command" "" '"$INSTDIR\Stager.exe" "%1"'
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecApp} "The app and the sample character."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "A shortcut on the desktop."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecAssoc} "Double-clicking a scene file opens it in Stager."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
  SetRegView 64
  Delete "$INSTDIR\Stager.exe"
  RMDir /r "$INSTDIR\samples"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\${APP_NAME}.lnk"
  Delete "$DESKTOP\${APP_NAME}.lnk"
  ReadRegStr $0 HKLM "Software\Classes\Stager.Stage\shell\open\command" ""
  StrCmp $0 '"$INSTDIR\Stager.exe" "%1"' 0 +4
    DeleteRegKey HKLM "Software\Classes\Stager.Stage"
    DeleteRegKey HKLM "Software\Classes\.stage"
    DeleteRegKey HKLM "Software\Classes\.stager"
  DeleteRegKey HKLM "${UNINST_KEY}"
  DeleteRegKey HKLM "Software\${APP_NAME}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
