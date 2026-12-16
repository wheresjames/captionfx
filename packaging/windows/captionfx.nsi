; CaptionFX's Windows setup program. packaging/windows/build-installer.ps1 builds CaptionFX,
; installs it into a staging folder, and runs:
;   makensis /DVERSION=<x.y.z> /DSTAGE=<staging folder> /DOUT=<setup.exe> captionfx.nsi
;
; For the current user, no administrator: %LOCALAPPDATA%\Programs\CaptionFX (bin\captionfx.exe
; and the DLLs, plugins\ (Qt's), share\captionfx\effects; build-installer.ps1 checks that the
; staged install holds nothing else, as this script removes exactly these), a Start menu entry, and an entry in
; Settings > Apps. Settings and the user's own effects (%APPDATA%\captionfx) are never in the
; install folder; the uninstaller deletes them only when asked.
;
; Silent:  setup.exe /S [/AUTOSTART=1|0] [/START=1|0] [/D=<folder>]
;          uninstall.exe /S                  (keeps the settings)
;   /AUTOSTART  start CaptionFX at login. Default: as it was set before; on a first install, yes
;   /START      start CaptionFX when setup ends. Default: only if it was running before

Unicode true
ManifestDPIAware true
SetCompressor /SOLID lzma
RequestExecutionLevel user

!include MUI2.nsh
!include LogicLib.nsh
!include FileFunc.nsh
!include nsDialogs.nsh

!ifndef VERSION
  !error "VERSION is set by build-installer.ps1"
!endif
!ifndef STAGE
  !error "STAGE is set by build-installer.ps1"
!endif
!ifndef OUT
  !define OUT "captionfx-${VERSION}-windows-x64-setup.exe"
!endif

!define APP "CaptionFX"
!define PUBLISHER "wheresjames"
!define URL "https://github.com/wheresjames/captionfx"
!define UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\CaptionFX"
!define RUNKEY "Software\Microsoft\Windows\CurrentVersion\Run"
!define EXE "$INSTDIR\bin\captionfx.exe"

Name "${APP}"
Caption "${APP} ${VERSION} setup"
UninstallCaption "Uninstall ${APP}"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\CaptionFX"
InstallDirRegKey HKCU "${UNINST}" "InstallLocation"
BrandingText "${APP} ${VERSION}"
ShowInstDetails show
ShowUninstDetails show
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APP}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "CompanyName" "${PUBLISHER}"
VIAddVersionKey "FileDescription" "${APP} setup"
VIAddVersionKey "LegalCopyright" "MIT license"

Var AutoStart      ; 1: start at login
Var AutoStartBox
Var StartAfter     ; 1: start CaptionFX when setup ends (silent)
Var WasRunning     ; 1: an upgrade stopped a running CaptionFX

!define MUI_ICON "${STAGE}\captionfx.ico"
!define MUI_UNICON "${STAGE}\captionfx.ico"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TEXT "This installs CaptionFX ${VERSION} for the current user. No administrator is needed.$\r$\n$\r$\nCaptionFX shows audio-reactive effects in the title bar of the active window, in a desktop widget and in the tray.$\r$\n$\r$\nIf CaptionFX is already installed, it is upgraded; its settings and effects stay."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${STAGE}\LICENSE.txt"
Page custom OptionsPage OptionsLeave
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TITLE "CaptionFX is installed"
!define MUI_FINISHPAGE_TEXT "CaptionFX runs in the taskbar corner (^ shows the hidden icons). Its menu switches effects and opens the settings.$\r$\n$\r$\nPlay some music to see it."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Start CaptionFX"
!define MUI_FINISHPAGE_RUN_FUNCTION StartApp
!define MUI_FINISHPAGE_LINK "CaptionFX's documentation"
!define MUI_FINISHPAGE_LINK_LOCATION "${URL}#readme"
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; ---- options ----------------------------------------------------------------------------------

Function .onInit
  ; As set before (the Run entry), else yes; /AUTOSTART overrides.
  ReadRegStr $0 HKCU "${RUNKEY}" "CaptionFX"
  ReadRegStr $1 HKCU "${UNINST}" "InstallLocation"
  ${If} $0 != ""
    StrCpy $AutoStart "1"
  ${ElseIf} $1 != ""
    StrCpy $AutoStart "0"
  ${Else}
    StrCpy $AutoStart "1"
  ${EndIf}
  StrCpy $StartAfter ""
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/AUTOSTART=" $1
  ${IfNot} ${Errors}
    StrCpy $AutoStart $1
  ${EndIf}
  ClearErrors
  ${GetOptions} $0 "/START=" $1
  ${IfNot} ${Errors}
    StrCpy $StartAfter $1
  ${EndIf}
FunctionEnd

Function OptionsPage
  !insertmacro MUI_HEADER_TEXT "Starting CaptionFX" "Whether CaptionFX starts at login"
  nsDialogs::Create 1018
  Pop $0
  ${NSD_CreateLabel} 0 0 100% 36u "CaptionFX runs in the background with an icon in the taskbar corner. It can be started from the Start menu, or at every login.$\r$\n$\r$\nThis can be changed later in CaptionFX's settings (General)."
  Pop $0
  ${NSD_CreateCheckbox} 0 46u 100% 12u "Start CaptionFX at login"
  Pop $AutoStartBox
  ${If} $AutoStart == "1"
    ${NSD_Check} $AutoStartBox
  ${EndIf}
  nsDialogs::Show
FunctionEnd

Function OptionsLeave
  ${NSD_GetState} $AutoStartBox $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $AutoStart "1"
  ${Else}
    StrCpy $AutoStart "0"
  ${EndIf}
FunctionEnd

Function StartApp
  Exec '"${EXE}"'
FunctionEnd

; ---- stopping a running CaptionFX -------------------------------------------------------------

; Asks the running CaptionFX to quit (it saves its settings), then waits until Windows lets
; its program file go. $0: 1 if one was running; "error" if the file stayed in use.
!macro StopCaptionFX un
Function ${un}StopCaptionFX
  StrCpy $R0 "0"
  ${If} ${FileExists} "${EXE}"
    nsExec::ExecToLog '"${EXE}" --quit'
    Pop $R1
    ${If} $R1 == "0"
      StrCpy $R0 "1"
    ${EndIf}
    ; Another copy (another configuration file, another user's session) keeps the file locked.
    StrCpy $R2 0
    ${Do}
      ClearErrors
      FileOpen $R3 "${EXE}" a
      ${IfNot} ${Errors}
        FileClose $R3
        ${Break}
      ${EndIf}
      IntOp $R2 $R2 + 1
      ${If} $R2 >= 20
        StrCpy $R0 "error"
        ${Break}
      ${EndIf}
      Sleep 500
    ${Loop}
  ${EndIf}
  StrCpy $0 $R0
FunctionEnd
!macroend
!insertmacro StopCaptionFX ""
!insertmacro StopCaptionFX "un."

; ---- installing -------------------------------------------------------------------------------

Section "CaptionFX" SecMain
  SetOutPath "$INSTDIR"
  StrCpy $WasRunning "0"
  ${If} ${FileExists} "${EXE}"
    DetailPrint "Upgrading the CaptionFX in $INSTDIR"
    Call StopCaptionFX
    ${If} $0 == "error"
      MessageBox MB_ICONEXCLAMATION|MB_OK "CaptionFX is still running (another copy of it, or another user's).$\r$\n$\r$\nQuit it from its tray menu, then run setup again." /SD IDOK
      SetErrorLevel 3
      Abort "CaptionFX is running: nothing was changed"
    ${EndIf}
    StrCpy $WasRunning $0
    ; Nothing of the version before stays (a DLL a newer Qt no longer has).
    RMDir /r "$INSTDIR\bin"
    RMDir /r "$INSTDIR\plugins"
    RMDir /r "$INSTDIR\share"
  ${EndIf}

  File /r "${STAGE}\*"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  CreateShortCut "$SMPROGRAMS\CaptionFX.lnk" "${EXE}" "" "${EXE}" 0 SW_SHOWNORMAL "" "Audio-reactive effects in the title bar"

  ; The same entry CaptionFX's own "Start CaptionFX at login" setting writes.
  ${If} $AutoStart == "1"
    WriteRegStr HKCU "${RUNKEY}" "CaptionFX" '"$INSTDIR\bin\captionfx.exe"'
  ${Else}
    DeleteRegValue HKCU "${RUNKEY}" "CaptionFX"
  ${EndIf}

  WriteRegStr HKCU "${UNINST}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${UNINST}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINST}" "Publisher" "${PUBLISHER}"
  WriteRegStr HKCU "${UNINST}" "URLInfoAbout" "${URL}"
  WriteRegStr HKCU "${UNINST}" "DisplayIcon" "${EXE}"
  WriteRegStr HKCU "${UNINST}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINST}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINST}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINST}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKCU "${UNINST}" "EstimatedSize" "$0"

  ; Silent: started again if it was running (or /START=1). Otherwise the finish page offers it.
  ${If} ${Silent}
    ${If} $StartAfter == ""
      StrCpy $StartAfter $WasRunning
    ${EndIf}
    ${If} $StartAfter == "1"
      Call StartApp
    ${EndIf}
  ${EndIf}
SectionEnd

; ---- uninstalling -----------------------------------------------------------------------------

Section "Uninstall"
  Call un.StopCaptionFX
  ${If} $0 == "error"
    MessageBox MB_ICONEXCLAMATION|MB_OK "CaptionFX is still running (another copy of it, or another user's).$\r$\n$\r$\nQuit it from its tray menu, then uninstall again." /SD IDOK
    SetErrorLevel 3
    Abort "CaptionFX is running: nothing was removed"
  ${EndIf}

  ; The login entry, if it starts this installation.
  ReadRegStr $0 HKCU "${RUNKEY}" "CaptionFX"
  ${If} $0 == '"$INSTDIR\bin\captionfx.exe"'
    DeleteRegValue HKCU "${RUNKEY}" "CaptionFX"
  ${EndIf}

  Delete "$SMPROGRAMS\CaptionFX.lnk"
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\plugins"
  RMDir /r "$INSTDIR\share"
  Delete "$INSTDIR\LICENSE.txt"
  Delete "$INSTDIR\captionfx.ico"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKCU "${UNINST}"

  ${If} ${FileExists} "$APPDATA\captionfx\*.*"
    MessageBox MB_YESNO|MB_ICONQUESTION "Also delete CaptionFX's settings and the effects made with it?$\r$\n$\r$\n($APPDATA\captionfx)" /SD IDNO IDNO keep
    RMDir /r "$APPDATA\captionfx"
    keep:
  ${EndIf}
SectionEnd
