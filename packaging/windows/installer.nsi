; The installer for Windows, for one user and without administrator rights. Made by tools/windows_installer.sh, which gives:
; VERSION such as 0.1.0, FOLDER with what gets installed, OUTPUT
Unicode true
!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "x64.nsh"

!define UNINSTALL "Software\Microsoft\Windows\CurrentVersion\Uninstall\Voxeler"
!define SCENE "Voxeler.Scene"

Name "Voxeler"
OutFile "${OUTPUT}"
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\Voxeler"
InstallDirRegKey HKCU "${UNINSTALL}" "InstallLocation"
SetCompressor /SOLID lzma
ManifestDPIAware true
BrandingText " "

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "Voxeler"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "Voxeler Setup"
VIAddVersionKey "CompanyName" "Voxeler"
VIAddVersionKey "LegalCopyright" "GPL 3.0"

!define MUI_ICON "..\icon\voxeler.ico"
!define MUI_UNICON "..\icon\voxeler.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\voxeler.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start Voxeler"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; Windows keeps the file of a running program, so that an update would end up half done.
!macro free_program un
Function ${un}free_program
  Exch $0
  ${DoWhile} ${FileExists} "$INSTDIR\$0"
    ClearErrors
    Delete "$INSTDIR\$0"
    ${IfNot} ${Errors}
      ${Break}
    ${EndIf}
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "$0 is running. Close Voxeler, and any assistant that is connected to it, then try again." /SD IDCANCEL IDRETRY again
    SetErrorLevel 1
    Abort
    again:
  ${Loop}
  Pop $0
FunctionEnd
!macroend
!insertmacro free_program ""
!insertmacro free_program "un."

!macro free_programs un
  Push "voxeler.exe"
  Call ${un}free_program
  Push "voxeler_mcp.exe"
  Call ${un}free_program
!macroend

Function .onInit
  ${IfNot} ${AtLeastWin10}
  ${OrIfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Voxeler needs Windows 10 or later, 64 bit." /SD IDOK
    Abort
  ${EndIf}
FunctionEnd

Section
  !insertmacro free_programs ""
  SetOutPath "$INSTDIR"
  File /r "${FOLDER}\*"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateShortcut "$SMPROGRAMS\Voxeler.lnk" "$INSTDIR\voxeler.exe"

  WriteRegStr HKCU "Software\Classes\${SCENE}" "" "Voxeler scene"
  WriteRegStr HKCU "Software\Classes\${SCENE}\DefaultIcon" "" "$INSTDIR\voxeler.exe,0"
  WriteRegStr HKCU "Software\Classes\${SCENE}\shell\open\command" "" '"$INSTDIR\voxeler.exe" "%1"'
  WriteRegStr HKCU "Software\Classes\.vxlr" "" "${SCENE}"
  WriteRegStr HKCU "Software\Classes\.vxlr\OpenWithProgids" "${SCENE}" ""
  ${RefreshShellIcons}

  WriteRegStr HKCU "${UNINSTALL}" "DisplayName" "Voxeler"
  WriteRegStr HKCU "${UNINSTALL}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTALL}" "DisplayIcon" "$INSTDIR\voxeler.exe"
  WriteRegStr HKCU "${UNINSTALL}" "Publisher" "Voxeler"
  WriteRegStr HKCU "${UNINSTALL}" "URLInfoAbout" "https://voxeler-app.github.io/"
  WriteRegStr HKCU "${UNINSTALL}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINSTALL}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINSTALL}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTALL}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "${UNINSTALL}" "EstimatedSize" $0
SectionEnd

; Only takes away what was installed, as the folder may hold something else. Settings and backups stay.
Section "Uninstall"
  !insertmacro free_programs "un."
  Delete "$INSTDIR\LICENSE.txt"
  RMDir /r "$INSTDIR\licenses"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Voxeler.lnk"
  DeleteRegKey HKCU "Software\Classes\${SCENE}"
  DeleteRegValue HKCU "Software\Classes\.vxlr\OpenWithProgids" "${SCENE}"
  ReadRegStr $0 HKCU "Software\Classes\.vxlr" ""
  ${If} $0 == "${SCENE}"
    DeleteRegValue HKCU "Software\Classes\.vxlr" ""
  ${EndIf}
  DeleteRegKey /ifempty HKCU "Software\Classes\.vxlr\OpenWithProgids"
  DeleteRegKey /ifempty HKCU "Software\Classes\.vxlr"
  DeleteRegKey HKCU "${UNINSTALL}"
  ${un.RefreshShellIcons}
SectionEnd
