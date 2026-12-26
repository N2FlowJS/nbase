; NSIS installer script for nbase (Windows x86_64)
; Build from Linux or Windows:
;   makensis -DVERSION=1.35.24 -DSTAGEDIR=/path/to/stage -DOUTFILE=nbase-1.35.24-Windows-x86_64-setup.exe packaging/windows/nbase.nsi

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "StrFunc.nsh"
!include "WinMessages.nsh"
${StrStr}

!ifndef VERSION
  !define VERSION "1.35.24"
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

; PE VersionInfo metadata for the installer executable
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "nbase"
VIAddVersionKey "CompanyName" "N2FlowJS"
VIAddVersionKey "LegalCopyright" "Copyright (c) 2025-2026 N2FlowJS (MIT License)"
VIAddVersionKey "FileDescription" "nbase Setup (Vector, Graph & Full-Text Database)"
VIAddVersionKey "FileVersion" "${VERSION}.0"
VIAddVersionKey "ProductVersion" "${VERSION}"

; Modern UI configuration (use repo-local DIB .ico & branded wizard/header BMPs)
!define MUI_ICON "..\..\assets\nbase.ico"
!define MUI_UNICON "..\..\assets\nbase.ico"
!define MUI_HEADERIMAGE
!define MUI_HEADERIMAGE_RIGHT
!define MUI_HEADERIMAGE_BITMAP "header.bmp"
!define MUI_HEADERIMAGE_UNBITMAP "header.bmp"
!define MUI_WELCOMEFINISHPAGE_BITMAP "wizard.bmp"
!define MUI_UNWELCOMEFINISHPAGE_BITMAP "wizard.bmp"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Welcome to nbase ${VERSION} Setup"
!define MUI_WELCOMEPAGE_TEXT "This wizard will install nbase (nbased.exe, nbase-cli.exe, nbase-mcp.exe, libnbase.dll, nbase Studio, headers, and pkg-config metadata) on your computer and start the nbase service at http://127.0.0.1:1307.$\r$\n$\r$\nClick Next to continue."
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\nbase-studio.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Launch nbase Studio"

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

  ; Stop running nbase binaries (NO /T — otherwise killing nbase-studio kills this installer!)
  nsExec::ExecToLog 'taskkill /IM nbase-studio.exe /F'
  nsExec::ExecToLog 'taskkill /IM nbase-mcp.exe /F'
  nsExec::ExecToLog 'taskkill /IM nbase-cli.exe /F'
  nsExec::ExecToLog 'taskkill /IM nbased.exe /F'
  Sleep 1200

  ; Clean up any previous .old files, then rename locked EXEs aside (NTFS allows rename even while AV/handle lingers)
  Delete /REBOOTOK "$INSTDIR\bin\*.old"
  IfFileExists "$INSTDIR\bin\nbased.exe" 0 +2
    Rename "$INSTDIR\bin\nbased.exe" "$INSTDIR\bin\nbased.exe.old"
  IfFileExists "$INSTDIR\bin\nbase-studio.exe" 0 +2
    Rename "$INSTDIR\bin\nbase-studio.exe" "$INSTDIR\bin\nbase-studio.exe.old"
  IfFileExists "$INSTDIR\bin\nbase-cli.exe" 0 +2
    Rename "$INSTDIR\bin\nbase-cli.exe" "$INSTDIR\bin\nbase-cli.exe.old"
  IfFileExists "$INSTDIR\bin\nbase-mcp.exe" 0 +2
    Rename "$INSTDIR\bin\nbase-mcp.exe" "$INSTDIR\bin\nbase-mcp.exe.old"
  IfFileExists "$INSTDIR\bin\libnbase.dll" 0 +2
    Rename "$INSTDIR\bin\libnbase.dll" "$INSTDIR\bin\libnbase.dll.old"
  Delete /REBOOTOK "$INSTDIR\bin\*.old"

  SetOutPath "$INSTDIR"
  SetOverwrite on
  File /r "${STAGEDIR}\bin"
  File /r "${STAGEDIR}\include"
  File /r "${STAGEDIR}\lib"
  File /r "${STAGEDIR}\share"

  ; Ensure default data directory exists
  CreateDirectory "$LOCALAPPDATA\nbase\data"

  ; Persist install dir & register direct auto-start (no VBScript / wscript dropper)
  WriteRegStr HKCU "Software\nbase" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "nbase" '$\"$INSTDIR\bin\nbased.exe$\" --host 127.0.0.1 --port 1307 --data-dir $\"$LOCALAPPDATA\nbase\data$\" --studio-dir $\"$INSTDIR\share\nbase\studio$\"'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "DisplayName" "nbase ${VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "Publisher" "N2FlowJS"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "DisplayIcon" "$INSTDIR\share\nbase\nbase.ico"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "UninstallString" "$\"$INSTDIR\uninstall.exe$\""
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "NoRepair" 1

  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase" "EstimatedSize" "$0"

  WriteUninstaller "$INSTDIR\uninstall.exe"

  ; Start Menu & Desktop shortcuts
  CreateDirectory "$SMPROGRAMS\nbase"
  CreateShortcut "$SMPROGRAMS\nbase\nbase Studio (Desktop).lnk" "$INSTDIR\bin\nbase-studio.exe" "" "$INSTDIR\share\nbase\nbase.ico" 0
  CreateShortcut "$SMPROGRAMS\nbase\nbase Studio (Web).lnk" "http://127.0.0.1:1307" "" "$INSTDIR\share\nbase\nbase.ico" 0
  CreateShortcut "$SMPROGRAMS\nbase\Start nbase Service.lnk" "$INSTDIR\bin\nbased.exe" '--host 127.0.0.1 --port 1307 --data-dir "$LOCALAPPDATA\nbase\data" --studio-dir "$INSTDIR\share\nbase\studio"' "$INSTDIR\share\nbase\nbase.ico" 0
  CreateShortcut "$SMPROGRAMS\nbase\Uninstall nbase.lnk" "$INSTDIR\uninstall.exe"
  CreateShortcut "$DESKTOP\nbase Studio.lnk" "$INSTDIR\bin\nbase-studio.exe" "" "$INSTDIR\share\nbase\nbase.ico" 0

  ; Add $INSTDIR\bin to User PATH directly via registry without duplicates
  ReadRegStr $0 HKCU "Environment" "Path"
  ${StrStr} $2 "$0" "$INSTDIR\bin"
  ${If} $0 == ""
    WriteRegExpandStr HKCU "Environment" "Path" "$INSTDIR\bin"
  ${ElseIf} $2 == ""
    WriteRegExpandStr HKCU "Environment" "Path" "$0;$INSTDIR\bin"
  ${EndIf}
  SendMessage ${HWND_BROADCAST} ${WM_SETTINGCHANGE} 0 "STR:Environment" /TIMEOUT=5000

  ; Write ready-to-use MCP client config snippet if not already present
  ${IfNot} ${FileExists} "$INSTDIR\mcp.json"
    FileOpen $4 "$INSTDIR\mcp.json" w
    FileWrite $4 '{$\r$\n'
    FileWrite $4 '  "mcpServers": {$\r$\n'
    FileWrite $4 '    "nbase": {$\r$\n'
    FileWrite $4 '      "command": "nbase-mcp.exe",$\r$\n'
    FileWrite $4 '      "args": ["--url", "http://127.0.0.1:1307"]$\r$\n'
    FileWrite $4 '    }$\r$\n'
    FileWrite $4 '  }$\r$\n'
    FileWrite $4 '}$\r$\n'
    FileClose $4
  ${EndIf}

  ; Auto-start nbased + Studio directly
  Exec '$\"$INSTDIR\bin\nbased.exe$\" --host 127.0.0.1 --port 1307 --data-dir $\"$LOCALAPPDATA\nbase\data$\" --studio-dir $\"$INSTDIR\share\nbase\studio$\"'
SectionEnd

Section "Uninstall"
  ; Stop running services and remove auto-start entry
  nsExec::ExecToLog 'taskkill /IM nbase-studio.exe /F'
  nsExec::ExecToLog 'taskkill /IM nbase-mcp.exe /F'
  nsExec::ExecToLog 'taskkill /IM nbase-cli.exe /F'
  nsExec::ExecToLog 'taskkill /IM nbased.exe /F'
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "nbase"

  Delete "$DESKTOP\nbase Studio.lnk"
  Delete "$SMPROGRAMS\nbase\nbase Studio.lnk"
  Delete "$SMPROGRAMS\nbase\nbase Studio (Desktop).lnk"
  Delete "$SMPROGRAMS\nbase\nbase Studio (Web).lnk"
  Delete "$SMPROGRAMS\nbase\Start nbase Service.lnk"
  Delete "$SMPROGRAMS\nbase\Uninstall nbase.lnk"
  RMDir "$SMPROGRAMS\nbase"

  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\include"
  RMDir /r "$INSTDIR\lib"
  RMDir /r "$INSTDIR\share"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"

  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\nbase"
  DeleteRegKey HKCU "Software\nbase"
SectionEnd
