; Stager installer (NSIS 3). Build: makensis installer/Stager.nsi  (after bin\Stager.exe is built)
Unicode true
SetCompressor /SOLID lzma

!define APP_NAME     "Stager"
!ifndef APP_VERSION
  !define APP_VERSION "1.1"
!endif
!define PUBLISHER    "Ben"
!define UNINST_KEY   "Software\Microsoft\Windows\CurrentVersion\Uninstall\Stager"
!define SM_FOLDER    "$SMPROGRAMS\${APP_NAME}"

!include "MUI2.nsh"
!include "x64.nsh"
!include "LogicLib.nsh"

Name "${APP_NAME}"
OutFile "StagerSetup.exe"
InstallDir "$PROGRAMFILES64\${APP_NAME}"
RequestExecutionLevel admin
BrandingText "${APP_NAME}"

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

; ---------------------------------------------------------------- install

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Stager needs 64-bit Windows 10 or newer."
    Abort
  ${EndIf}
  SetRegView 64
  SetShellVarContext all
  ; Reinstall / upgrade into the folder used last time.
  ReadRegStr $0 HKLM "Software\${APP_NAME}" "InstallDir"
  ${If} $0 != ""
    StrCpy $INSTDIR $0
  ${EndIf}
FunctionEnd

Section "Stager (required)" SecApp
  SectionIn RO
  SetOutPath "$INSTDIR"
  File "..\bin\Stager.exe"
  ; the ray tracer's denoiser (Intel Open Image Denoise) and its licences
  File "..\bin\OpenImageDenoise.dll"
  File "..\bin\OpenImageDenoise_core.dll"
  File "..\bin\OpenImageDenoise_device_cpu.dll"
  File "..\bin\OpenImageDenoise_device_cuda.dll"
  File "..\bin\tbb12.dll"
  File "..\CHANGELOG.md"
  SetOutPath "$INSTDIR\licenses\OpenImageDenoise"
  File "..\third_party\oidn\licenses\*.txt"
  SetOutPath "$INSTDIR\samples"
  File "..\bin\samples\Jigsaw.fbx"
  File "..\bin\samples\uv_grid.png"

  WriteUninstaller "$INSTDIR\Uninstall.exe"

  ; Start menu: a Stager folder with the app and its uninstaller.
  Delete "$SMPROGRAMS\${APP_NAME}.lnk"          ; shortcut from older installers
  CreateDirectory "${SM_FOLDER}"
  CreateShortcut "${SM_FOLDER}\${APP_NAME}.lnk" "$INSTDIR\Stager.exe"
  CreateShortcut "${SM_FOLDER}\Uninstall ${APP_NAME}.lnk" "$INSTDIR\Uninstall.exe"

  ; Settings > Apps > Installed apps entry.
  WriteRegStr HKLM "Software\${APP_NAME}" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "${APP_NAME}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "${PUBLISHER}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\Stager.exe"
  WriteRegStr HKLM "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKLM "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "EstimatedSize" 68000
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
  !insertmacro MUI_DESCRIPTION_TEXT ${SecApp} "The app, the ray tracer's denoiser, the sample character and the uninstaller."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "A shortcut on the desktop."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecAssoc} "Double-clicking a scene file opens it in Stager."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

; ---------------------------------------------------------------- uninstall

Function un.onInit
  SetRegView 64
  SetShellVarContext all
FunctionEnd

Section "Uninstall"
  ; Stager must be closed, or its .exe can't be deleted.
  retry:
  ClearErrors
  Delete "$INSTDIR\Stager.exe"
  Delete "$INSTDIR\OpenImageDenoise.dll"
  Delete "$INSTDIR\OpenImageDenoise_core.dll"
  Delete "$INSTDIR\OpenImageDenoise_device_cpu.dll"
  Delete "$INSTDIR\OpenImageDenoise_device_cuda.dll"
  Delete "$INSTDIR\tbb12.dll"
  Delete "$INSTDIR\CHANGELOG.md"
  RMDir /r "$INSTDIR\licenses"
  ${If} ${Errors}
  ${AndIf} ${FileExists} "$INSTDIR\Stager.exe"
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Stager is still running. Close it, then click Retry." /SD IDCANCEL IDRETRY retry
    Abort
  ${EndIf}

  RMDir /r "$INSTDIR\samples"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"

  ; Shortcuts (all-users folder, plus the per-user ones older installers made).
  Delete "${SM_FOLDER}\${APP_NAME}.lnk"
  Delete "${SM_FOLDER}\Uninstall ${APP_NAME}.lnk"
  RMDir "${SM_FOLDER}"
  Delete "$DESKTOP\${APP_NAME}.lnk"
  SetShellVarContext current
  Delete "$SMPROGRAMS\${APP_NAME}.lnk"
  Delete "$DESKTOP\${APP_NAME}.lnk"

  ; Settings and layouts live in %LOCALAPPDATA%\Stager. Renders in Documents are never touched.
  ${If} ${FileExists} "$LOCALAPPDATA\${APP_NAME}\*.*"
    MessageBox MB_YESNO|MB_ICONQUESTION "Also delete your Stager settings and saved layouts?$\n$\nYour renders in Documents\Stager are kept either way." /SD IDNO IDNO keep_settings
    RMDir /r "$LOCALAPPDATA\${APP_NAME}"
  keep_settings:
  ${EndIf}

  ; File association, only if it still points at this install.
  ReadRegStr $0 HKLM "Software\Classes\Stager.Stage\shell\open\command" ""
  ${If} $0 == '"$INSTDIR\Stager.exe" "%1"'
    DeleteRegKey HKLM "Software\Classes\Stager.Stage"
    DeleteRegKey HKLM "Software\Classes\.stage"
    DeleteRegKey HKLM "Software\Classes\.stager"
  ${EndIf}

  DeleteRegKey HKLM "${UNINST_KEY}"
  DeleteRegKey HKLM "Software\${APP_NAME}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
