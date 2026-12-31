[Setup]
AppId=ScreenSnap
AppName=ScreenSnap
AppVersion=1.0
AppPublisher=blakeyi
AppPublisherURL=https://github.com/blakeyi/ScreenSnap
DefaultDirName={localappdata}\Programs\ScreenSnap
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.15063
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\ScreenSnap.exe
SetupIconFile=..\res\ScreenSnap.ico
OutputDir=..\dist
OutputBaseFilename=ScreenSnap-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Files]
Source: "..\dist\ScreenSnap.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE.txt"; DestDir: "{app}"
Source: "..\res\ATTRIBUTION.md"; DestDir: "{app}"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart"; Description: "Start ScreenSnap with Windows"; GroupDescription: "Startup:"

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "ScreenSnap"; ValueData: """{app}\ScreenSnap.exe"" -silent"; Tasks: autostart

[Icons]
Name: "{autoprograms}\ScreenSnap"; Filename: "{app}\ScreenSnap.exe"
Name: "{autodesktop}\ScreenSnap"; Filename: "{app}\ScreenSnap.exe"; Tasks: desktopicon

[Code]
procedure RemoveStartupEntry;
var
  Command, RunKey, ExePath: String;
begin
  RunKey := 'Software\Microsoft\Windows\CurrentVersion\Run';
  ExePath := ExpandConstant('"{app}\ScreenSnap.exe"');
  if RegQueryStringValue(HKCU, RunKey, 'ScreenSnap', Command) and
     ((CompareText(Command, ExePath) = 0) or
      (CompareText(Command, ExePath + ' -silent') = 0)) then
    RegDeleteValue(HKCU, RunKey, 'ScreenSnap');
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and not WizardIsTaskSelected('autostart') then
    RemoveStartupEntry;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    RemoveStartupEntry;
end;
