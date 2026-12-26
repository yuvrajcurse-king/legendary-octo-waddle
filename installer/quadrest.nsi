; QUADREST installer (NSIS 3).  Build with scripts/release.sh, or by hand:
;   makensis -DVERSION=0.6.0 -DEXE=build/QUADREST.exe -DOUTFILE=dist/QUADREST-Setup-0.6.0.exe installer/quadrest.nsi
Unicode true
!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "WinMessages.nsh"

!ifndef VERSION
  !define VERSION "0.6.0"
!endif
!ifndef EXE
  !define EXE "..\build\QUADREST.exe"
!endif
!ifndef OUTFILE
  !define OUTFILE "QUADREST-Setup-${VERSION}.exe"
!endif

; Build with -DAUTO_INSTALL to get an installer that accepts everything and installs with no dialogs at all.
!ifdef AUTO_INSTALL
  SilentInstall silent
  SilentUninstall silent
!endif

Name "QUADREST"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\QUADREST"
InstallDirRegKey HKLM "Software\QUADREST" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
BrandingText "QUADREST ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "QUADREST"
VIAddVersionKey "FileDescription" "QUADREST installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "QUADREST"

!define MUI_ICON "quadrest.ico"
!define MUI_UNICON "quadrest.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\QUADREST.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start QUADREST"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "EULA.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  SetRegView 64
  ; ask a running QUADREST to close itself (it puts every Windows setting back before it exits)
  FindWindow $0 "QuadrestMainWindow"
  ${If} $0 != 0
    SendMessage $0 32799 0 0   ; QUADREST private "exit now" message (WM_CLOSE would only hide it to the tray)
    Sleep 2500
  ${EndIf}
FunctionEnd

Section "QUADREST" SecMain
  SectionIn RO
  SetRegView 64
  SetOutPath "$INSTDIR"
  File "/oname=QUADREST.exe" "${EXE}"
  File "EULA.txt"
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  SetShellVarContext all
  CreateDirectory "$SMPROGRAMS\QUADREST"
  CreateShortcut "$SMPROGRAMS\QUADREST\QUADREST.lnk" "$INSTDIR\QUADREST.exe"
  CreateShortcut "$SMPROGRAMS\QUADREST\Uninstall QUADREST.lnk" "$INSTDIR\Uninstall.exe"
  CreateShortcut "$DESKTOP\QUADREST.lnk" "$INSTDIR\QUADREST.exe"

  ; Phone Remote: allow QUADREST on PRIVATE (home / work) networks only, never on public ones
  nsExec::Exec 'netsh advfirewall firewall delete rule name="QUADREST Phone Remote"'
  nsExec::Exec 'netsh advfirewall firewall add rule name="QUADREST Phone Remote" dir=in action=allow program="$INSTDIR\QUADREST.exe" enable=yes profile=private protocol=TCP'

  WriteRegStr HKLM "Software\QUADREST" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QUADREST" "DisplayName" "QUADREST"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QUADREST" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QUADREST" "Publisher" "QUADREST"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QUADREST" "DisplayIcon" "$INSTDIR\QUADREST.exe"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QUADREST" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QUADREST" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QUADREST" "NoModify" 1
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QUADREST" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QUADREST" "EstimatedSize" "$0"
SectionEnd

Function un.onInit
  FindWindow $0 "QuadrestMainWindow"
  ${If} $0 != 0
    SendMessage $0 32799 0 0
    Sleep 2500
  ${EndIf}
FunctionEnd

Section "Uninstall"
  SetRegView 64
  SetShellVarContext all
  Delete "$INSTDIR\QUADREST.exe"
  Delete "$INSTDIR\EULA.txt"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\QUADREST\QUADREST.lnk"
  Delete "$SMPROGRAMS\QUADREST\Uninstall QUADREST.lnk"
  RMDir "$SMPROGRAMS\QUADREST"
  Delete "$DESKTOP\QUADREST.lnk"
  nsExec::Exec 'netsh advfirewall firewall delete rule name="QUADREST Phone Remote"'
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\QUADREST"
  DeleteRegKey HKLM "Software\QUADREST"
  ; settings, logs and the license key live in the user's profile; keep them unless the user says otherwise
  SetShellVarContext current
  IfSilent +3
  MessageBox MB_YESNO|MB_ICONQUESTION "Also delete your QUADREST settings, logs and license key?$\r$\n(Choose No if you plan to reinstall.)" IDNO +2
  RMDir /r "$LOCALAPPDATA\QUADREST"
SectionEnd
