; DisplayMaster installer (Inno Setup 7). Built by tools\package.ps1 from dist\DisplayMaster.
;   ISCC /DAppVersion=0.1.0 /DSourceDir=..\..\dist\DisplayMaster DisplayMaster.iss
; Silent install on other machines:  DisplayMaster-Setup.exe /VERYSILENT [/TASKS="vdd,firewall"]
; In-app updates run it with /SILENT /relaunch=1 (keeps the previous choices, starts the app again).
; Language: asked at the start (preselected from Windows' display language); /LANG=de picks one.

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\dist\DisplayMaster"
#endif

[Setup]
AppId={{8C1B7E2A-4F63-4D3B-9A3E-6E2B1D5C7A90}
AppName=DisplayMaster
AppVersion={#AppVersion}
AppVerName=DisplayMaster {#AppVersion}
AppPublisher=DisplayMaster contributors
AppComments=Use an Android tablet or phone as a second screen
DefaultDirName={autopf}\DisplayMaster
DefaultGroupName=DisplayMaster
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 10 1809+: synthetic pen/touch injection and the built-in mDNS responder.
MinVersion=10.0.17763
OutputDir=..\..\dist
OutputBaseFilename=DisplayMaster-Setup-{#AppVersion}
SetupIconFile=..\ui\DisplayMaster.App\Assets\AppIcon.ico
UninstallDisplayIcon={app}\DisplayMaster.exe
UninstallDisplayName=DisplayMaster
; Windows 11 look, light or dark like Windows itself. Pictures: tools\make_icons.py.
WizardStyle=modern dynamic windows11
WizardImageFile=images\panel-*.png
WizardSmallImageFile=images\logo-*.png
; Welcome, folder, options, done. The options page is the last one before installing, so there's
; no separate "ready" page (CurPageChanged names its button).
DisableWelcomePage=no
DisableReadyPage=yes
Compression=lzma2/ultra64
SolidCompression=yes
CloseApplications=force
RestartApplications=no
; Always offer the language choice, not only when Windows' language has no translation.
ShowLanguageDialog=yes

; Each language: Inno Setup's translation of its own pages, then ours (lang\*.isl). The first
; entry is the fallback when Windows' language isn't listed. To add one, see lang\en.isl.
[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl,lang\en.isl"
Name: "de"; MessagesFile: "compiler:Languages\German.isl,lang\de.isl"
Name: "zh_CN"; MessagesFile: "compiler:Languages\ChineseSimplified.isl,lang\zh_CN.isl"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl,lang\ja.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl,lang\es.isl"
Name: "pt_BR"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl,lang\pt_BR.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl,lang\fr.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl,lang\it.isl"
Name: "pl"; MessagesFile: "compiler:Languages\Polish.isl,lang\pl.isl"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl,lang\ru.isl"
Name: "tr"; MessagesFile: "compiler:Languages\Turkish.isl,lang\tr.isl"
Name: "ko"; MessagesFile: "compiler:Languages\Korean.isl,lang\ko.isl"

[Tasks]
Name: "vdd"; Description: "{cm:TaskVdd}"; GroupDescription: "{cm:ComponentsGroup}"
Name: "firewall"; Description: "{cm:TaskFirewall}"; GroupDescription: "{cm:ComponentsGroup}"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\DisplayMaster"; Filename: "{app}\DisplayMaster.exe"; Comment: "{cm:ShortcutComment}"

[Registry]
; Start at sign-in is a switch in the app (Settings; per user, HKCU). Earlier installers set it
; machine-wide: drop that entry. Uninstalling removes the per-user one.
Root: HKLM; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueName: "DisplayMaster"; Flags: deletevalue
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "DisplayMaster"; \
  Flags: uninsdeletevalue dontcreatekey
; Remember whether we installed the driver, so uninstall only removes what it added.
Root: HKLM; Subkey: "Software\DisplayMaster"; ValueType: dword; ValueName: "InstalledVdd"; ValueData: 1; \
  Flags: uninsdeletekey; Tasks: vdd

[Run]
Filename: "{app}\DisplayMasterHost.exe"; Parameters: "--install-vdd ""{app}\driver"" --log auto"; \
  StatusMsg: "{cm:StatusInstallVdd}"; Flags: runhidden waituntilterminated; Tasks: vdd
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\setup\setup-helpers.ps1"" -Action Install -AppDir ""{app}"" {code:FirewallSwitch}"; \
  StatusMsg: "{cm:StatusRegisterEngine}"; Flags: runhidden waituntilterminated
Filename: "{app}\DisplayMaster.exe"; Description: "{cm:LaunchProgram,DisplayMaster}"; Flags: postinstall nowait skipifsilent runasoriginaluser
Filename: "{app}\DisplayMaster.exe"; Flags: nowait runasoriginaluser; Check: RelaunchRequested

[UninstallRun]
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\setup\setup-helpers.ps1"" -Action Uninstall -AppDir ""{app}"""; \
  Flags: runhidden waituntilterminated; RunOnceId: "RemoveTaskAndFirewall"

[UninstallDelete]
Type: filesandordirs; Name: "{app}"

[Code]
function RelaunchRequested: Boolean;
begin
  Result := ExpandConstant('{param:relaunch|0}') = '1';
end;

function FirewallSwitch(Param: String): String;
begin
  if WizardIsTaskSelected('firewall') then Result := '-Firewall' else Result := '';
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID in [wpSelectTasks, wpReady] then
    WizardForm.NextButton.Caption := SetupMessage(msgButtonInstall)
  else if CurPageID = wpFinished then
    WizardForm.NextButton.Caption := SetupMessage(msgButtonFinish)
  else
    WizardForm.NextButton.Caption := SetupMessage(msgButtonNext);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Installed: Cardinal;
  Code: Integer;
begin
  if CurUninstallStep <> usUninstall then Exit;
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/IM DisplayMaster.exe /F', '', SW_HIDE, ewWaitUntilTerminated, Code);
  // The driver may be shared with other tools (e.g. game streaming): only remove it if we added it, and ask.
  if RegQueryDWordValue(HKLM, 'Software\DisplayMaster', 'InstalledVdd', Installed) and (Installed = 1) then
    if UninstallSilent or
       (MsgBox(CustomMessage('RemoveVddQuestion') + #13#10 + CustomMessage('RemoveVddHint'),
               mbConfirmation, MB_YESNO) = IDYES) then
      Exec(ExpandConstant('{app}\DisplayMasterHost.exe'), '--uninstall-vdd', '', SW_HIDE, ewWaitUntilTerminated, Code);
end;
