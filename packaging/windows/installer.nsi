; Forma Windows installer (NSIS). Built by CI:
;   makensis -DVERSION=0.3.0 -DSRCDIR=<unpacked package> -DOUTFILE=<setup.exe> installer.nsi
Unicode true
!include "MUI2.nsh"

Name "Forma ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\Forma"
InstallDirRegKey HKLM "Software\Forma" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma

!define MUI_ICON "${SRCDIR}\forma.ico"
!define MUI_UNICON "${SRCDIR}\forma.ico"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${SRCDIR}\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\forma.exe"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "Forma" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"
  File /r "${SRCDIR}\*.*"
  WriteRegStr HKLM "Software\Forma" "InstallDir" "$INSTDIR"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateDirectory "$SMPROGRAMS\Forma"
  CreateShortcut "$SMPROGRAMS\Forma\Forma.lnk" "$INSTDIR\bin\forma.exe" "" "$INSTDIR\forma.ico"
  CreateShortcut "$SMPROGRAMS\Forma\Game Creator Companion.lnk" "$INSTDIR\bin\forma-game-creator.exe" "" "$INSTDIR\forma.ico"
  CreateShortcut "$SMPROGRAMS\Forma\Uninstall Forma.lnk" "$INSTDIR\Uninstall.exe"
  CreateShortcut "$DESKTOP\Forma.lnk" "$INSTDIR\bin\forma.exe" "" "$INSTDIR\forma.ico"
  ; .scena, .forma, .materia and .spina files (and .gsketch, from before the rename) open in Forma
  WriteRegStr HKCR ".scena" "" "Forma.Model"
  WriteRegStr HKCR ".materia" "" "Forma.Model"
  WriteRegStr HKCR ".spina" "" "Forma.Model"
  WriteRegStr HKCR ".forma" "" "Forma.Model"
  WriteRegStr HKCR ".gsketch" "" "Forma.Model"
  WriteRegStr HKCR "Forma.Model" "" "Forma Model"
  WriteRegStr HKCR "Forma.Model\DefaultIcon" "" "$INSTDIR\forma.ico"
  WriteRegStr HKCR "Forma.Model\shell\open\command" "" '"$INSTDIR\bin\forma.exe" "%1"'
  ; their previews in Explorer: bin\forma_thumbs.dll (src/shell/WindowsThumbnails.cpp; the same CLSID there), 64-bit
  !define THUMBS "{9571380C-3F38-4195-8895-B6CBF4CF1694}"
  !define THUMBNAILER "{E357FCCD-A995-4576-B01F-234630154E96}"
  SetRegView 64
  WriteRegStr HKLM "Software\Classes\CLSID\${THUMBS}" "" "Forma file previews"
  WriteRegStr HKLM "Software\Classes\CLSID\${THUMBS}\InprocServer32" "" "$INSTDIR\bin\forma_thumbs.dll"
  WriteRegStr HKLM "Software\Classes\CLSID\${THUMBS}\InprocServer32" "ThreadingModel" "Apartment"
  WriteRegStr HKLM "Software\Classes\.scena\ShellEx\${THUMBNAILER}" "" "${THUMBS}"
  WriteRegStr HKLM "Software\Classes\.forma\ShellEx\${THUMBNAILER}" "" "${THUMBS}"
  WriteRegStr HKLM "Software\Classes\.materia\ShellEx\${THUMBNAILER}" "" "${THUMBS}"
  WriteRegStr HKLM "Software\Classes\.gsketch\ShellEx\${THUMBNAILER}" "" "${THUMBS}"
  SetRegView 32
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'   ; (SHCNE_ASSOCCHANGED: Explorer looks again)
  ; Apps & features
  !define UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\Forma"
  WriteRegStr HKLM "${UNINST}" "DisplayName" "Dev1lroot Software: Forma"
  WriteRegStr HKLM "${UNINST}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINST}" "Publisher" "Dev1lroot Software"
  WriteRegStr HKLM "${UNINST}" "DisplayIcon" "$INSTDIR\forma.ico"
  WriteRegStr HKLM "${UNINST}" "URLInfoAbout" "https://github.com/Dev1lroot/Forma"
  WriteRegStr HKLM "${UNINST}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKLM "${UNINST}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST}" "NoRepair" 1
SectionEnd

Section "Uninstall"
  Delete "$DESKTOP\Forma.lnk"
  RMDir /r "$SMPROGRAMS\Forma"
  DeleteRegKey HKCR ".forma"
  DeleteRegKey HKCR ".scena"
  DeleteRegKey HKCR ".materia"
  DeleteRegKey HKCR ".spina"
  DeleteRegKey HKCR ".gsketch"
  DeleteRegKey HKCR "Forma.Model"
  SetRegView 64
  DeleteRegKey HKLM "Software\Classes\CLSID\{9571380C-3F38-4195-8895-B6CBF4CF1694}"
  DeleteRegKey HKLM "Software\Classes\.scena\ShellEx\{E357FCCD-A995-4576-B01F-234630154E96}"
  DeleteRegKey HKLM "Software\Classes\.forma\ShellEx\{E357FCCD-A995-4576-B01F-234630154E96}"
  DeleteRegKey HKLM "Software\Classes\.materia\ShellEx\{E357FCCD-A995-4576-B01F-234630154E96}"
  DeleteRegKey HKLM "Software\Classes\.gsketch\ShellEx\{E357FCCD-A995-4576-B01F-234630154E96}"
  SetRegView 32
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Forma"
  DeleteRegKey HKLM "Software\Forma"
  RMDir /r "$INSTDIR"
SectionEnd
