!define SOWEWARE_NAME  "PrettyText"
!define PRODUCT_PUBLISHER "${SOWEWARE_NAME}, Inc. All rights reserved."
!define PRODUCT_WEB_SITE "http://www.prettytext.cc/"
!define PRODUCT_DIR_REGKEY "Software\Microsoft\Windows\CurrentVersion\${SOWEWARE_NAME}"
!define PRODUCT_UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${SOWEWARE_NAME}"
!define PRODUCT_UNINST_ROOT_KEY "HKCU"

!define DEFAULT_DIR    "$LOCALAPPDATA\${SOWEWARE_NAME}"	

; The MSVC 14.x runtime DLLs are shipped app-local (see scripts/release_to_public.bat).
; Microsoft's redistribution terms require the notice to accompany the DLLs, so
; release_to_github.py stages MSVC_Runtime_License.txt and MainSection installs it
; next to them.

; "Min" ships only the baseline grammars (json/xml/markdown); "Full" ships all
; of them. Downloaded languages go into the same "tree-sitter-plugin" folder.
!ifndef PACKTYPE
  !define PACKTYPE "Full"
!endif
!include "MUI.nsh"
!include "nsDialogs.nsh"

!define MUI_ABORTWARNING
!define MUI_ICON "${F_PATH}\logo.ico"
!define MUI_UNICON "${F_PATH}\logo.ico"

!insertmacro MUI_PAGE_WELCOME
;!insertmacro MUI_PAGE_LICENSE "${F_PATH}\License.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\PrettyText.exe"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

!insertmacro MUI_RESERVEFILE_INSTALLOPTIONS


VIProductVersion "${PRODUCT_VERSION}"
VIAddVersionKey /LANG=${LANG_English} "ProductName" "${SOWEWARE_NAME}"
VIAddVersionKey /LANG=${LANG_English} "Comments" "${SOWEWARE_NAME}"
VIAddVersionKey /LANG=${LANG_English} "CompanyName" "${SOWEWARE_NAME}"
VIAddVersionKey /LANG=${LANG_English} "LegalTrademarks" "${SOWEWARE_NAME}, Inc. All rights reserved"
VIAddVersionKey /LANG=${LANG_English} "LegalCopyright" "${PRODUCT_PUBLISHER}"
VIAddVersionKey /LANG=${LANG_English} "FileDescription" "${SOWEWARE_NAME}"
VIAddVersionKey /LANG=${LANG_English} "FileVersion" "${PRODUCT_VERSION}"
VIAddVersionKey /LANG=${LANG_English} "ProductVersion" "${PRODUCT_VERSION}"

Name "${SOWEWARE_NAME}"
!if "${PACKTYPE}" == "Min"
  OutFile "${SOWEWARE_NAME}InstallerMin.exe"
!else
  OutFile "${SOWEWARE_NAME}InstallerFull.exe"
!endif
InstallDir "${DEFAULT_DIR}"
InstallDirRegKey HKCU "${PRODUCT_UNINST_KEY}" "InstallDir"
ShowInstDetails show
ShowUnInstDetails show
RequestExecutionLevel user

Section "MainSection" SEC01
  RMDir /r "$TEMP\${SOWEWARE_NAME}"
  ; The GUI queries its own copy of eclone.db now; the old mmap snapshot file
  ; (several hundred MB) is never read again. Remove it on upgrade.
  Delete "$LOCALAPPDATA\PrettyText\eclone.snap"
  Delete "$LOCALAPPDATA\PrettyText\eclone.snap.tmp"
  Call ClearLastInstall
  SetOutPath "$INSTDIR"
  SetOverwrite on
  File "${F_PATH}\*.exe"
  File "${F_PATH}\*.dll"
  ; Microsoft Visual Studio 2022 / MSVC 14.x runtime redistribution notice.
  File "${F_PATH}\MSVC_Runtime_License.txt"

  ; Grammar plugins: one DLL per language in a subdirectory. Min ships the
  ; baseline set; Full ships all of them. A future core ABI bump adds a new
  ; channel directory next to this one.
  SetOutPath "$INSTDIR\tree-sitter-plugin"
  !if "${PACKTYPE}" == "Min"
    File "${F_PATH}\tree-sitter-plugin\TreeSitterJson.dll"
    File "${F_PATH}\tree-sitter-plugin\TreeSitterXml.dll"
    File "${F_PATH}\tree-sitter-plugin\TreeSitterMarkdown.dll"
  !else
    File "${F_PATH}\tree-sitter-plugin\*.dll"
  !endif
  SetOutPath "$INSTDIR"
  ;File /r ".\setting"
  CreateShortCut "$DESKTOP\${SOWEWARE_NAME}.lnk" "$INSTDIR\PrettyText.exe"
SectionEnd

Section -AdditionalIcons
  ;SetShellVarContext all
  CreateDirectory "$SMPROGRAMS\${SOWEWARE_NAME}"
  WriteIniStr "$INSTDIR\${SOWEWARE_NAME}.url" "InternetShortcut" "URL" "${PRODUCT_WEB_SITE}"
  CreateShortCut "$SMPROGRAMS\${SOWEWARE_NAME}\${SOWEWARE_NAME}.lnk" "$INSTDIR\${SOWEWARE_NAME}"
  CreateShortCut "$SMPROGRAMS\${SOWEWARE_NAME}\Homepage.lnk" "$INSTDIR\${SOWEWARE_NAME}.url"
  CreateShortCut "$SMPROGRAMS\${SOWEWARE_NAME}\uninst.lnk" "$INSTDIR\uninst.exe"
SectionEnd

Section -Post
  WriteUninstaller "$INSTDIR\uninst.exe"
  

  WriteRegStr HKCU "${PRODUCT_DIR_REGKEY}" "" "$INSTDIR\PrettyText.exe"
  WriteRegStr HKCU "${PRODUCT_DIR_REGKEY}" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "${PRODUCT_DIR_REGKEY}" "InstallType" "${INSTTYPE}"
  WriteRegStr HKCU "${PRODUCT_DIR_REGKEY}" "PackType" "${PACKTYPE}"


  WriteRegStr HKCU "${PRODUCT_UNINST_KEY}" "DisplayName" "$(^Name)"
  WriteRegStr HKCU "${PRODUCT_UNINST_KEY}" "UninstallString" '"$INSTDIR\uninst.exe"'
  WriteRegStr HKCU "${PRODUCT_UNINST_KEY}" "DisplayIcon" "$INSTDIR\PrettyText.exe"
  WriteRegStr HKCU "${PRODUCT_UNINST_KEY}" "DisplayVersion" "${PRODUCT_VERSION}"
  WriteRegStr HKCU "${PRODUCT_UNINST_KEY}" "URLInfoAbout" "${PRODUCT_WEB_SITE}"
  WriteRegStr HKCU "${PRODUCT_UNINST_KEY}" "Publisher" "${PRODUCT_PUBLISHER}"
  

  WriteRegStr HKCU "${PRODUCT_UNINST_KEY}" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "${PRODUCT_UNINST_KEY}" "InstallLocation" "$INSTDIR"
SectionEnd

Section Uninstall
  Delete "$LOCALAPPDATA\PrettyText\eclone.snap"
  Delete "$LOCALAPPDATA\PrettyText\eclone.snap.tmp"
  RMDir /r "$INSTDIR"
  RMDir /r "$APPDATA\${SOWEWARE_NAME}"
  Delete "$DESKTOP\${SOWEWARE_NAME}.lnk"
  DeleteRegKey HKCU "${PRODUCT_UNINST_KEY}"	
  DeleteRegKey HKCU "${PRODUCT_DIR_REGKEY}"	
  ;SetShellVarContext all
  RMDir /r "$SMPROGRAMS\${SOWEWARE_NAME}"
  SetAutoClose true
SectionEnd

Function .onInit
	Call CloseClient
FunctionEnd

Function .onInstSuccess
	IfSilent 0 +3
    ExecShell "open" "$INSTDIR\PrettyText.exe"
    Return
FunctionEnd

Function un.onInit
	Call un.CloseClient
	MessageBox MB_ICONQUESTION|MB_YESNO|MB_DEFBUTTON2 "Are you sure you want to completely remove $(^Name),And all its components?" IDYES +2 IDNO +3
	Abort
FunctionEnd

Function un.onUninstSuccess
	HideWindow
	MessageBox MB_ICONINFORMATION|MB_OK "$(^Name) Successfully removed from your computer."
FunctionEnd

Function CloseClient
	nsExec::ExecToLog 'taskkill /IM PrettyText.exe /F'
	nsExec::ExecToLog 'taskkill /IM PrettyTextSrv.exe /F'
	; The index service runs elevated, so taskkill from this unelevated installer
	; would be denied. It exits when the stop marker appears in its database
	; directory; taskkill stays as the fallback.
	CreateDirectory "$APPDATA\prettytext"
	CreateDirectory "$APPDATA\prettytext\file_index"
	FileOpen $0 "$APPDATA\prettytext\file_index\prettytext_srv.stop" w
	FileClose $0
	Sleep 1500
	nsExec::ExecToLog 'taskkill /IM prettytext_srv.exe /F'
FunctionEnd

Function un.CloseClient
	nsExec::ExecToLog 'taskkill /IM PrettyText.exe /F'
	nsExec::ExecToLog 'taskkill /IM PrettyTextSrv.exe /F'
	CreateDirectory "$APPDATA\prettytext"
	CreateDirectory "$APPDATA\prettytext\file_index"
	FileOpen $0 "$APPDATA\prettytext\file_index\prettytext_srv.stop" w
	FileClose $0
	Sleep 1500
	nsExec::ExecToLog 'taskkill /IM prettytext_srv.exe /F'
FunctionEnd

Function ClearLastInstall
	 ReadRegStr $R1 HKCU "${PRODUCT_DIR_REGKEY}" "InstallDir"
	${If} $R1 != ""
		; Preserve downloaded/tree-sitter plugins across updates: move the plugin
		; directory aside, wipe the old install, then restore it.
		RMDir /r "$TEMP\${SOWEWARE_NAME}_plugins"
		IfFileExists "$R1\tree-sitter-plugin" 0 +2
			Rename "$R1\tree-sitter-plugin" "$TEMP\${SOWEWARE_NAME}_plugins"
		RMDir /r "$R1"
		RMDir "$R1"
		IfFileExists "$TEMP\${SOWEWARE_NAME}_plugins" 0 +3
			CreateDirectory "$R1"
			Rename "$TEMP\${SOWEWARE_NAME}_plugins" "$R1\tree-sitter-plugin"
		; Drop the previously bundled grammar DLLs so Min/Full switches stay exact
		; (Full -> Min must not keep the extra top-level DLLs). Downloaded plugins
		; live in v<abi>\<id>\<version> subdirectories and are kept.
		Delete "$R1\tree-sitter-plugin\*.dll"
	${EndIf}
FunctionEnd