[Setup]
AppId=ScreenSnap
AppName=ScreenSnap
AppVersion=1.0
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

[Icons]
Name: "{autoprograms}\ScreenSnap"; Filename: "{app}\ScreenSnap.exe"

[Code]
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Command, RunKey: String;
begin
  RunKey := 'Software\Microsoft\Windows\CurrentVersion\Run';
  if (CurUninstallStep = usUninstall) and
     RegQueryStringValue(HKCU, RunKey, 'ScreenSnap', Command) and
     (CompareText(Command, ExpandConstant('"{app}\ScreenSnap.exe"')) = 0) then
    RegDeleteValue(HKCU, RunKey, 'ScreenSnap');
end;
