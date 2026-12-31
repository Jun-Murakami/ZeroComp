; ZeroComp Installer Script for Inno Setup
; Requires Inno Setup 6.3.0 or later (for dark mode support)

#define MyAppName "ZeroComp"
#define MyAppPublisher "Jun Murakami"
#define MyAppURL "https://jun-murakami.web.app"
#define MyAppExeName "ZeroComp.exe"
#define MyAppId "{61922569-E62F-4E1A-A6AE-ED04C2452FFD}"

; The AppId that this product shared with ZeroEQ before 1.5.0 (see TidyOldCommonEntry)
#define OldCommonAppId "{958903A3-15F0-41FA-A06C-E438C7396F46}"
#define SiblingName "ZeroEQ"
#define SiblingAppId "{83508534-C3E4-4C55-97B8-C4570E27DBAF}"

; Version is read from VERSION file during build
#ifndef MyAppVersion
  #define MyAppVersion "1.0.0"
#endif

[Setup]
AppId={{#MyAppId}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
AllowNoIcons=yes
LicenseFile=LICENSE
OutputDir=releases\{#MyAppVersion}
OutputBaseFilename=ZeroComp_{#MyAppVersion}_Windows_Setup
SetupIconFile=cmake\icon.ico
UninstallDisplayIcon={uninstallexe}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern dynamic zircon
PrivilegesRequired=admin
ArchitecturesInstallIn64BitMode=x64
DisableDirPage=no
DisableWelcomePage=no
DisableReadyPage=no
DisableFinishedPage=no
ShowLanguageDialog=no
UsePreviousAppDir=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Types]
Name: "full"; Description: "Full installation"
Name: "compact"; Description: "Compact installation"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "standalone"; Description: "Standalone Application"; Types: full custom
Name: "vst3"; Description: "VST3 Plugin"; Types: full compact custom
Name: "clap"; Description: "CLAP Plugin"; Types: full compact custom
Name: "aax"; Description: "AAX Plugin (Pro Tools)"; Types: full custom

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Components: standalone; Flags: unchecked
Name: "quicklaunchicon"; Description: "{cm:CreateQuickLaunchIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Components: standalone; Flags: unchecked; OnlyBelowVersion: 6.1

[Files]
; Standalone Application
Source: "releases\{#MyAppVersion}\Windows\ZeroComp.exe"; DestDir: "{code:GetStandalonePath}"; Flags: ignoreversion; Components: standalone
Source: "build\plugin\ZeroComp_artefacts\Release\Standalone\*.dll"; DestDir: "{code:GetStandalonePath}"; Flags: ignoreversion skipifsourcedoesntexist; Components: standalone

; VST3 Plugin
Source: "releases\{#MyAppVersion}\Windows\ZeroComp.vst3\*"; DestDir: "{code:GetVST3Path}\ZeroComp.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs; Components: vst3

; CLAP Plugin — 単一ファイル（.clap = DLL に拡張子を付けたもの）
Source: "releases\{#MyAppVersion}\Windows\ZeroComp.clap"; DestDir: "{code:GetCLAPPath}"; Flags: ignoreversion; Components: clap

; AAX Plugin — バンドル全体を丸ごとコピー（入れ子は PrepareToInstall で事前削除により防止）
Source: "releases\{#MyAppVersion}\Windows\ZeroComp.aaxplugin\*"; DestDir: "{code:GetAAXPath}\ZeroComp.aaxplugin"; Flags: ignoreversion recursesubdirs createallsubdirs; Components: aax


; License and Documentation (install to standalone path if selected, otherwise to program files)
Source: "LICENSE"; DestDir: "{code:GetDocPath}"; Flags: ignoreversion

; Visual C++ Redistributable will be downloaded only if needed

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{code:GetStandalonePath}\{#MyAppExeName}"; Components: standalone
Name: "{group}\{cm:UninstallProgram,{#MyAppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{code:GetStandalonePath}\{#MyAppExeName}"; Tasks: desktopicon; Components: standalone
Name: "{userappdata}\Microsoft\Internet Explorer\Quick Launch\{#MyAppName}"; Filename: "{code:GetStandalonePath}\{#MyAppExeName}"; Tasks: quicklaunchicon; Components: standalone

[Run]
; Install Visual C++ Redistributable only if needed
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/quiet /norestart"; StatusMsg: "Installing Microsoft Visual C++ Redistributables..."; Check: NeedsVCRedist; Flags: waituntilterminated skipifdoesntexist

; Optionally run the standalone app after installation (disabled)
; Filename: "{code:GetStandalonePath}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent; Components: standalone

[UninstallDelete]
; Clean up any generated files
Type: filesandordirs; Name: "{code:GetStandalonePath}\logs"
Type: filesandordirs; Name: "{code:GetStandalonePath}\presets"
Type: filesandordirs; Name: "{localappdata}\ZeroComp"
Type: filesandordirs; Name: "{userappdata}\ZeroComp"

[Registry]
; Register VST3 plugin location
Root: HKLM64; Subkey: "Software\VST3"; ValueType: string; ValueName: "ZeroComp"; ValueData: "{code:GetVST3Path}\ZeroComp.vst3"; Flags: uninsdeletevalue; Components: vst3

; Register CLAP plugin location（CLAP 規約に厳密なレジストリ要件は無いが、参照用に同じパターンで残す）
Root: HKLM64; Subkey: "Software\CLAP"; ValueType: string; ValueName: "ZeroComp"; ValueData: "{code:GetCLAPPath}\ZeroComp.clap"; Flags: uninsdeletevalue; Components: clap

; Register AAX plugin location
Root: HKLM64; Subkey: "Software\Avid\ProTools\AAX"; ValueType: string; ValueName: "ZeroComp"; ValueData: "{code:GetAAXPath}\ZeroComp.aaxplugin"; Flags: uninsdeletevalue; Components: aax

[Code]
const
  UninstallEntries = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\';
  OwnEntry = UninstallEntries + '{#MyAppId}_is1';
  SiblingEntry = UninstallEntries + '{#SiblingAppId}_is1';
  OldCommonEntry = UninstallEntries + '{#OldCommonAppId}_is1';

var
  DownloadPage: TDownloadWizardPage;
  VCRedistNeeded: Boolean;
  PathSelectionPage: TInputDirWizardPage;
  StandalonePath: String;
  VST3Path: String;
  CLAPPath: String;
  AAXPath: String;

function NeedsVCRedist(): Boolean;
var
  Version: String;
begin
  // Check for Visual C++ 2019-2022 Redistributable (14.30 or higher)
  // These versions share the same registry keys
  Result := not (RegQueryStringValue(HKLM64, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Version', Version) or
                 RegQueryStringValue(HKLM64, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\X64', 'Version', Version) or
                 RegQueryStringValue(HKLM64, 'SOFTWARE\WOW6432Node\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Version', Version));

  if not Result then
  begin
    Log('Visual C++ Runtime found: ' + Version);
    // Check if version is 14.30 or higher (VS2019-2022)
    if CompareStr(Version, 'v14.30') < 0 then
    begin
      Result := True;
      Log('Visual C++ Runtime version too old, update needed');
    end;
  end
  else
  begin
    Log('Visual C++ Runtime not found, installation needed');
  end;

  VCRedistNeeded := Result;
end;

function OnDownloadProgress(const Url, FileName: String; const Progress, ProgressMax: Int64): Boolean;
begin
  if Progress = ProgressMax then
    Log(Format('Successfully downloaded file to {tmp}: %s', [FileName]));
  Result := True;
end;

// The folder of the last installation, so that an update replaces the files instead of adding a second
// copy. [Registry] keeps the ones of the plugin formats.
function PreviousFolder(Key, Default: String): String;
var
  Path: String;
begin
  Result := Default;
  if RegQueryStringValue(HKLM64, Key, '{#MyAppName}', Path) and (FileExists(Path) or DirExists(Path)) then
    Result := ExtractFileDir(Path);
end;

// The same for the standalone application. Before 1.5.0 only its Start Menu shortcut knew the folder.
function PreviousAppFolder(Default: String): String;
var
  Folder, Group, OldGroup, Target: String;
  Shell, Shortcut: Variant;
begin
  Result := Default;
  Folder := GetPreviousData('StandalonePath', '');
  if (Folder <> '') and FileExists(Folder + '\{#MyAppExeName}') then
  begin
    Result := Folder;
    Exit;
  end;

  if not RegQueryStringValue(HKLM64, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#MyAppId}_is1', 'Inno Setup: Icon Group', Group) then
  begin
    Group := '{#MyAppName}';
#ifdef OldCommonAppId
    if RegQueryStringValue(HKLM64, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#OldCommonAppId}_is1', 'Inno Setup: Icon Group', OldGroup) then
      Group := OldGroup;
#endif
  end;
  Group := ExpandConstant('{commonprograms}') + '\' + Group + '\{#MyAppName}.lnk';
  if FileExists(Group) then
  begin
    try
      Shell := CreateOleObject('WScript.Shell');
      Shortcut := Shell.CreateShortcut(Group);
      Target := Shortcut.TargetPath;
      if FileExists(Target) then
        Result := ExtractFileDir(Target);
    except
      Log('Could not read ' + Group + ': ' + GetExceptionMessage);
    end;
  end;
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  if IsComponentSelected('standalone') then
    SetPreviousData(PreviousDataKey, 'StandalonePath', StandalonePath)
  else
    SetPreviousData(PreviousDataKey, 'StandalonePath', GetPreviousData('StandalonePath', ''));
end;

procedure InitializeWizard;
var
  LeftOut: String;
begin
  VCRedistNeeded := False;

  // What was left out the last time stays out. Setup does this by itself, but only for its own AppId.
  if not RegKeyExists(HKLM64, OwnEntry) and (ExpandConstant('{param:COMPONENTS|}') = '') and
     RegQueryStringValue(HKLM64, OldCommonEntry, 'Inno Setup: Deselected Components', LeftOut) and (LeftOut <> '') then
  begin
    StringChangeEx(LeftOut, ',', ',!', True);
    WizardSelectComponents('!' + LeftOut);
  end;

  // Create download page for Visual C++ Redistributable
  DownloadPage := CreateDownloadPage(SetupMessage(msgWizardPreparing), SetupMessage(msgPreparingDesc), @OnDownloadProgress);

  // Create custom directory selection page (shown after component selection)
  PathSelectionPage := CreateInputDirPage(wpSelectComponents,
    'Select Installation Paths',
    'Where should each component be installed?',
    'Select the installation folders for each component you have chosen to install.',
    False, '');

  // Add input fields for each component
  PathSelectionPage.Add('Standalone Application:');
  PathSelectionPage.Values[0] := PreviousAppFolder(ExpandConstant('{autopf}\ZeroComp'));

  PathSelectionPage.Add('VST3 Plugin:');
  PathSelectionPage.Values[1] := PreviousFolder('Software\VST3', ExpandConstant('{commoncf64}\VST3'));

  PathSelectionPage.Add('CLAP Plugin:');
  PathSelectionPage.Values[2] := PreviousFolder('Software\CLAP', ExpandConstant('{commoncf64}\CLAP'));

  PathSelectionPage.Add('AAX Plugin (Pro Tools):');
  PathSelectionPage.Values[3] := PreviousFolder('Software\Avid\ProTools\AAX', ExpandConstant('{commoncf64}\Avid\Audio\Plug-Ins'));
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := False;

  // Skip the default directory page since we use custom path selection
  if PageID = wpSelectDir then
  begin
    Result := True;
  end
  // Skip the path selection page if no components are selected
  else if PageID = PathSelectionPage.ID then
  begin
    Result := not (IsComponentSelected('standalone') or IsComponentSelected('vst3') or IsComponentSelected('clap') or IsComponentSelected('aax'));

    // Dynamically show/hide path inputs based on selected components
    if not Result then
    begin
      PathSelectionPage.Edits[0].Visible := IsComponentSelected('standalone');
      PathSelectionPage.Buttons[0].Visible := IsComponentSelected('standalone');
      PathSelectionPage.PromptLabels[0].Visible := IsComponentSelected('standalone');

      PathSelectionPage.Edits[1].Visible := IsComponentSelected('vst3');
      PathSelectionPage.Buttons[1].Visible := IsComponentSelected('vst3');
      PathSelectionPage.PromptLabels[1].Visible := IsComponentSelected('vst3');

      PathSelectionPage.Edits[2].Visible := IsComponentSelected('clap');
      PathSelectionPage.Buttons[2].Visible := IsComponentSelected('clap');
      PathSelectionPage.PromptLabels[2].Visible := IsComponentSelected('clap');

      PathSelectionPage.Edits[3].Visible := IsComponentSelected('aax');
      PathSelectionPage.Buttons[3].Visible := IsComponentSelected('aax');
      PathSelectionPage.PromptLabels[3].Visible := IsComponentSelected('aax');
    end;
  end
  else if PageID = DownloadPage.ID then
    Result := not VCRedistNeeded;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;

  // Store the selected paths when leaving the path selection page
  if CurPageID = PathSelectionPage.ID then
  begin
    StandalonePath := PathSelectionPage.Values[0];
    VST3Path := PathSelectionPage.Values[1];
    CLAPPath := PathSelectionPage.Values[2];
    AAXPath := PathSelectionPage.Values[3];
  end
  else if CurPageID = wpReady then
  begin
    // Check and download Visual C++ Redistributable only if needed
    if NeedsVCRedist() then
    begin
      if SuppressibleMsgBox('Microsoft Visual C++ Redistributables are required but not installed.' + #13#10 + #13#10 +
                            'Would you like to download and install them now?' + #13#10 +
                            '(Required for ZeroComp to run properly)', mbConfirmation, MB_YESNO, IDYES) = IDYES then
      begin
        DownloadPage.Clear;
        DownloadPage.Add('https://aka.ms/vs/17/release/vc_redist.x64.exe', 'vc_redist.x64.exe', '');
        DownloadPage.Show;
        try
          DownloadPage.Download;
          Result := True;
        except
          SuppressibleMsgBox('Failed to download Visual C++ Redistributables.' + #13#10 +
                             'ZeroComp may not work properly without them.' + #13#10 + #13#10 +
                             'You can download them manually from:' + #13#10 +
                             'https://aka.ms/vs/17/release/vc_redist.x64.exe', mbError, MB_OK, IDOK);
          Result := True; // Continue installation anyway
        end;
      end
      else
      begin
        SuppressibleMsgBox('Warning: ZeroComp may not work without Visual C++ Redistributables.' + #13#10 + #13#10 +
                           'You can download them later from:' + #13#10 +
                           'https://aka.ms/vs/17/release/vc_redist.x64.exe', mbInformation, MB_OK, IDOK);
      end;
    end
    else
    begin
      Log('Visual C++ Redistributables already installed, skipping download');
    end;
  end;
end;

// kernel32 call used by ClearAttributesTree
function SetFileAttributes(lpFileName: String; dwFileAttributes: Cardinal): Bool;
  external 'SetFileAttributesW@kernel32.dll stdcall';

// Clears the read-only / hidden / system attributes of Path and everything below it. An AAX
// bundle folder can be read-only (its icon comes from a desktop.ini); DelTree then empties it
// but cannot remove the folder itself, which looked like "in use by Pro Tools".
// Does not follow reparse points: they lead out of the bundle. Same as Synth-80 / Synth81Z.
procedure ClearAttributesTree(Path: String);
var
  FindRec: TFindRec;
  Child: String;
begin
  SetFileAttributes(Path, FILE_ATTRIBUTE_NORMAL);
  if FindFirst(Path + '\*', FindRec) then
  begin
    try
      repeat
        if (FindRec.Name <> '.') and (FindRec.Name <> '..') then
        begin
          Child := Path + '\' + FindRec.Name;
          if ((FindRec.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0) and
             ((FindRec.Attributes and FILE_ATTRIBUTE_REPARSE_POINT) = 0) then
            ClearAttributesTree(Child)
          else
            SetFileAttributes(Child, FILE_ATTRIBUTE_NORMAL);
        end;
      until not FindNext(FindRec);
    finally
      FindClose(FindRec);
    end;
  end;
end;

// Before 1.5.0, ZeroComp and ZeroEQ had the same AppId by mistake, and Windows took them for one product:
// one Start Menu folder, one entry in "Apps", and one uninstaller that removed both. Each has its own
// AppId now. This puts the old common entry in order, once the new files are installed:
// - ZeroEQ is still there from an old installer: the entry stays, for ZeroEQ
// - otherwise the entry goes. Its uninstaller is not run: the files belong to this installation now
function OldSiblingInstalled(OldGroup: String): Boolean;
var
  Path: String;
begin
  Result := not RegKeyExists(HKLM64, SiblingEntry) and
    ((RegQueryStringValue(HKLM64, 'Software\VST3', '{#SiblingName}', Path) and DirExists(Path)) or
     (RegQueryStringValue(HKLM64, 'Software\CLAP', '{#SiblingName}', Path) and FileExists(Path)) or
     (RegQueryStringValue(HKLM64, 'Software\Avid\ProTools\AAX', '{#SiblingName}', Path) and DirExists(Path)) or
     ((OldGroup <> '') and FileExists(OldGroup + '\{#SiblingName}.lnk')));
end;

procedure TidyOldCommonEntry;
var
  Uninstaller, OldGroup, DisplayName: String;
begin
  if not RegQueryStringValue(HKLM64, OldCommonEntry, 'UninstallString', Uninstaller) then
    Exit;
  Uninstaller := RemoveQuotes(Uninstaller);

  // Our shortcuts in the old folder, which can be the one of the other product
  if RegQueryStringValue(HKLM64, OldCommonEntry, 'Inno Setup: Icon Group', OldGroup) and (OldGroup <> '') then
  begin
    OldGroup := ExpandConstant('{commonprograms}') + '\' + OldGroup;
    if WizardNoIcons or (CompareText(OldGroup, ExpandConstant('{group}')) <> 0) then
    begin
      DeleteFile(OldGroup + '\{#MyAppName}.lnk');
      DeleteFile(OldGroup + '\' + FmtMessage(CustomMessage('UninstallProgram'), ['{#MyAppName}']) + '.lnk');
      RemoveDir(OldGroup); // only if it is empty
    end;
  end;

  if OldSiblingInstalled(OldGroup) then
  begin
    Log('The old common entry stays, for {#SiblingName}');
    if RegQueryStringValue(HKLM64, OldCommonEntry, 'DisplayName', DisplayName) and (Pos('{#MyAppName}', DisplayName) = 1) then
    begin
      RegWriteStringValue(HKLM64, OldCommonEntry, 'DisplayName', '{#SiblingName}');
      RegDeleteValue(HKLM64, OldCommonEntry, 'DisplayVersion');
    end;
    Exit;
  end;

  Log('Removing the old common entry: ' + Uninstaller);
  if (Pos('unins', Lowercase(ExtractFileName(Uninstaller))) = 1) and
     (CompareText(Uninstaller, ExpandConstant('{uninstallexe}')) <> 0) then
  begin
    DeleteFile(Uninstaller);
    DeleteFile(ChangeFileExt(Uninstaller, '.dat'));
    DeleteFile(ChangeFileExt(Uninstaller, '.msg'));
    RemoveDir(ExtractFileDir(Uninstaller)); // only if it is empty
  end;
  RegDeleteKeyIncludingSubkeys(HKLM64, OldCommonEntry);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    TidyOldCommonEntry;
end;

// Helper functions to get installation paths
function GetStandalonePath(Param: String): String;
begin
  if StandalonePath = '' then
    Result := ExpandConstant('{autopf}\ZeroComp')
  else
    Result := StandalonePath;
end;

function GetVST3Path(Param: String): String;
begin
  if VST3Path = '' then
    Result := ExpandConstant('{commoncf64}\VST3')
  else
    Result := VST3Path;
end;

function GetCLAPPath(Param: String): String;
begin
  if CLAPPath = '' then
    Result := ExpandConstant('{commoncf64}\CLAP')
  else
    Result := CLAPPath;
end;

function GetAAXPath(Param: String): String;
begin
  if AAXPath = '' then
    Result := ExpandConstant('{commoncf64}\Avid\Audio\Plug-Ins')
  else
    Result := AAXPath;
end;

function GetDocPath(Param: String): String;
begin
  // Install docs to standalone path if it's selected, otherwise to default
  if IsComponentSelected('standalone') then
    Result := GetStandalonePath('')
  else
    Result := ExpandConstant('{autopf}\ZeroComp');
end;

// True while a program has the file open, such as a DAW with the plugin loaded. Does not change the
// file. Tried more than once: a virus scanner can hold it for a moment.
function FileInUse(Path: String): Boolean;
var
  Stream: TFileStream;
  I: Integer;
begin
  Result := False;
  if not FileExists(Path) then
    Exit;
  SetFileAttributes(Path, FILE_ATTRIBUTE_NORMAL); // a read-only file cannot be opened for writing
  for I := 1 to 4 do
  begin
    try
      Stream := TFileStream.Create(Path, fmOpenReadWrite or fmShareExclusive);
      Stream.Free;
      Result := False;
      Exit;
    except
      Result := True;
      Sleep(250);
    end;
  end;
  Log('In use: ' + Path);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  InUse, Bundle: String;
begin
  Result := '';

  // Everything is checked before anything is removed: when this stops, the old version still works
  InUse := '';
  if IsComponentSelected('vst3') and FileInUse(GetVST3Path('') + '\{#MyAppName}.vst3\Contents\x86_64-win\{#MyAppName}.vst3') then
    InUse := InUse + '- VST3 Plugin' + #13#10;
  if IsComponentSelected('clap') and FileInUse(GetCLAPPath('') + '\{#MyAppName}.clap') then
    InUse := InUse + '- CLAP Plugin' + #13#10;
  if IsComponentSelected('aax') and FileInUse(GetAAXPath('') + '\{#MyAppName}.aaxplugin\Contents\x64\{#MyAppName}.aaxplugin') then
    InUse := InUse + '- AAX Plugin (Pro Tools)' + #13#10;
  if IsComponentSelected('standalone') and FileInUse(GetStandalonePath('') + '\{#MyAppExeName}') then
    InUse := InUse + '- Standalone Application' + #13#10;
  if InUse <> '' then
  begin
    if SuppressibleMsgBox('These parts of {#MyAppName} are in use:' + #13#10 + #13#10 + InUse + #13#10 +
                          'Please close your DAW and the standalone application, and try again.' + #13#10 + #13#10 +
                          'Continue anyway? (Installation may fail)', mbConfirmation, MB_YESNO, IDNO) = IDNO then
    begin
      Result := '{#MyAppName} is in use. Please close your DAW and try again.';
      Exit;
    end;
  end;

  // 既存の AAX バンドルを丸ごと削除してからインストール（入れ子防止）
  Bundle := GetAAXPath('') + '\{#MyAppName}.aaxplugin';
  if IsComponentSelected('aax') and DirExists(Bundle) then
  begin
    Log('Removing existing AAX bundle to avoid nested installation');
    ClearAttributesTree(Bundle);
    if not DelTree(Bundle, True, True, True) then
    begin
      Log('Failed to remove existing AAX bundle (possibly in use)');
      if SuppressibleMsgBox('The AAX plugin appears to be in use by Pro Tools.' + #13#10 + #13#10 +
                            'Please close Pro Tools and try again.' + #13#10 + #13#10 +
                            'Continue anyway? (Installation may fail)', mbConfirmation, MB_YESNO, IDNO) = IDNO then
        Result := 'Plugin files are locked. Please close Pro Tools and try again.';
    end;
  end;
end;

procedure DeinitializeUninstall();
begin
  // Clean up any remaining files
  DelTree(ExpandConstant('{localappdata}\ZeroComp'), True, True, True);
  DelTree(ExpandConstant('{userappdata}\ZeroComp'), True, True, True);
end;
