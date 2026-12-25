; NSIS installer script for nbase (Windows x86_64)
; Build from Linux or Windows:
;   makensis -DVERSION=1.26.0 -DSTAGEDIR=/path/to/stage -DOUTFILE=nbase-1.26.0-Windows-x86_64-setup.exe packaging/windows/nbase.nsi

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

!ifndef VERSION
  !define VERSION "1.26.0"
!endif
!ifndef STAGEDIR
  !define STAGEDIR "/tmp/nbase-win64-stage"
!endif
!ifndef OUTFILE
  !define OUTFILE "nbase-${VERSION}-Windows-x86_64-setup.exe"
!endif

Name "nbase ${VERSION}"
OutFile "${OUTFILE}"
Unicode True
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\nbase"
InstallDirRegKey HKCU "Software\nbase" "InstallDir"

; Modern UI configuration
!define MUI_ICON "${STAGEDIR}\share\nbase\nbase.ico"
!define MUI_UNICON "${STAGEDIR}\share\nbase\nbase.ico"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Welcome to nbase ${VERSION} Setup"
!define MUI_WELCOMEPAGE_TEXT "This wizard will install nbase (nbased.exe, nbase-cli.exe, libnbase.dll, nbase Studio, headers, and pkg-config metadata) on your computer and start the nbase service at http://127.0.0.1:1307.$\r$\n$\r$\nClick Next to continue."
!define MUI_FINISHPAGE_RUN "cmd.exe"
!define MUI_FINISHPAGE_RUN_PARAMETERS "/c start $\"$\" $\"http://127.0.0.1:1307$\""
!define MUI_FINISHPAGE_RUN_TEXT "Open nbase Studio in browser (http://127.0.0.1:1307)"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${STAGEDIR}\share\doc\libnbase\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; Helper macro to append/remove $INSTDIR\bin from HKCU\Environment\Path
!define ENV_KEY "Environment"

Section "nbase (Core Engine, Studio, CLI & Service)" SecMain
  SectionIn RO

  ; Stop any running nbased.exe before overwriting binaries
  nsExec::ExecToLog 'taskkill /IM nbased.exe /F'

  SetOutPath "$INSTDIR"
  File /r "${STAGEDIR}\bin"
  File /r "${STAGEDIR}\include"
  File /r "${STAGEDIR}\lib"
  File /r "${STAGEDIR}\share"

  ; Ensure default data directory exists
  CreateDirectory "$LOCALAPPDATA\nbase\data"

  ; Write hidden-console VBScript launcher for nbased + Studio
  FileOpen $0 "$INSTDIR\run-nbased.vbs" w
  FileWrite $0 'Set sh = CreateObject("WScript.Shell")$\r$\n'
  FileWrite $0 'sh.Run """$INSTDIR\bin\nbased.exe"" --host 127.0.0.1 --port 1307 --data-dir ""$LOCALAPPDATA\nbase\data"" --studio-dir ""$INSTDIR\share\nbase\studio""", 0, False$\r$\n'
  FileClose $0

  ; Persist install dir & register in Add/Remove Programs (HKCU)
  WriteRegStr HKCU "Software\nbase" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "nbase" 'wscript.exe "$INSTDIR\run-nbased.vbs"'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "DisplayName" "nbase ${VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "Publisher" "n2flowjs"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "DisplayIcon" "$INSTDIR\share\nbase\nbase.ico"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "UninstallString" "$\"$INSTDIR\uninstall.exe$\""
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "NoRepair" 1

  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "EstimatedSize" "$0"

  WriteUninstaller "$INSTDIR\uninstall.exe"

  ; Start Menu shortcuts
  CreateDirectory "$SMPROGRAMS\nbase"
  CreateShortcut "$SMPROGRAMS\nbase\nbase Studio.lnk" "http://127.0.0.1:1307" "" "$INSTDIR\share\nbase\nbase.ico" 0
  CreateShortcut "$SMPROGRAMS\nbase\Start nbase Service.lnk" "wscript.exe" '"$INSTDIR\run-nbased.vbs"'
  CreateShortcut "$SMPROGRAMS\nbase\Uninstall nbase.lnk" "$INSTDIR\uninstall.exe"

  ; Add $INSTDIR\bin to User PATH via PowerShell (safe, avoids 1024-byte NSIS string limit)
  nsExec::ExecToLog 'powershell -NoProfile -ExecutionPolicy Bypass -Command "$$bin = ''$INSTDIR\bin''; $$cur = [Environment]::GetEnvironmentVariable(''Path'', ''User''); $$parts = @(); if ($$cur) { $$parts = $$cur -split '';'' | Where-Object { $$_ -ne '''' } }; if ($$parts -notcontains $$bin) { [Environment]::SetEnvironmentVariable(''Path'', (($$parts + $$bin) -join '';''), ''User'') }"'

  ; Auto-start nbased + Studio immediately
  Exec 'wscript.exe "$INSTDIR\run-nbased.vbs"'
SectionEnd

Section "Uninstall"
  ; Stop running service and remove auto-start entry
  nsExec::ExecToLog 'taskkill /IM nbased.exe /F'
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "nbase"

  ; Remove $INSTDIR\bin from User PATH
  nsExec::ExecToLog 'powershell -NoProfile -ExecutionPolicy Bypass -Command "$$bin = ''$INSTDIR\bin''; $$cur = [Environment]::GetEnvironmentVariable(''Path'', ''User''); if ($$cur) { $$parts = $$cur -split '';'' | Where-Object { $$_ -ne '''' -and $$_ -ne $$bin }; [Environment]::SetEnvironmentVariable(''Path'', ($$parts -join '';''), ''User'') }"'

  Delete "$SMPROGRAMS\nbase\nbase Studio.lnk"
  Delete "$SMPROGRAMS\nbase\Start nbase Service.lnk"
  Delete "$SMPROGRAMS\nbase\Uninstall nbase.lnk"
  RMDir "$SMPROGRAMS\nbase"

  Delete "$INSTDIR\run-nbased.vbs"
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\include"
  RMDir /r "$INSTDIR\lib"
  RMDir /r "$INSTDIR\share"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"

  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase"
  DeleteRegKey HKCU "Software\nbase"
SectionEnd
