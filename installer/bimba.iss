; One installer for Bimba-Tune, Bimba-Key and Bimba-Tone. Built by release.ps1.
#ifndef Version
  #define Version "1.0.0"
#endif
#define Build "..\build"

[Setup]
AppId={{8F3B6C1E-5A2D-4E7B-9C41-6D1AB1BA0001}
AppName=Bimba Plugins
AppVersion={#Version}
AppVerName=Bimba Plugins {#Version}
AppPublisher=Bimba
DefaultDirName={autopf}\Bimba Plugins
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=Bimba-Setup
Compression=lzma2
SolidCompression=yes
CloseApplications=no
WizardStyle=modern

[Tasks]
Name: "autoupdate"; Description: "Update the plugins automatically (checks GitHub every few hours and installs new versions by itself)"

[Files]
Source: "{#Build}\BimbaTune_artefacts\Release\VST3\Bimba-Tune.vst3\*"; DestDir: "{commoncf64}\VST3\Bimba-Tune.vst3"; Excludes: "*.exp,*.lib,*.pdb"; Flags: recursesubdirs createallsubdirs ignoreversion
Source: "{#Build}\BimbaKey_artefacts\Release\VST3\Bimba-Key.vst3\*"; DestDir: "{commoncf64}\VST3\Bimba-Key.vst3"; Excludes: "*.exp,*.lib,*.pdb"; Flags: recursesubdirs createallsubdirs ignoreversion
Source: "{#Build}\BimbaTone_artefacts\Release\VST3\Bimba-Tone.vst3\*"; DestDir: "{commoncf64}\VST3\Bimba-Tone.vst3"; Excludes: "*.exp,*.lib,*.pdb"; Flags: recursesubdirs createallsubdirs ignoreversion
Source: "update.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "public-key.xml"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\dist\NOTICES.txt"; DestDir: "{app}"; Flags: ignoreversion

[Run]
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\update.ps1"" -Register"; Flags: runhidden; Tasks: autoupdate
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\update.ps1"" -Unregister"; Flags: runhidden; Tasks: not autoupdate

[UninstallRun]
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\update.ps1"" -Unregister"; Flags: runhidden; RunOnceId: "updatetask"

[UninstallDelete]
Type: files; Name: "{app}\update.log"

[Code]
function CreateFileW(Name: String; Access, Share, Security, Creation, Flags, Template: Cardinal): Cardinal;
  external 'CreateFileW@kernel32.dll stdcall';
function CloseHandle(Handle: Cardinal): Boolean;
  external 'CloseHandle@kernel32.dll stdcall';

// A plugin loaded by music software cannot be opened for writing.
function InUse(Name: String): Boolean;
var
  Path: String;
  Handle: Cardinal;
begin
  Result := False;
  Path := ExpandConstant('{commoncf64}\VST3\') + Name + '.vst3\Contents\x86_64-win\' + Name + '.vst3';
  if FileExists(Path) then
  begin
    Handle := CreateFileW(Path, $40000000, 0, 0, 3, 0, 0);
    if Handle = $FFFFFFFF then
      Result := True
    else
      CloseHandle(Handle);
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if InUse('Bimba-Tune') or InUse('Bimba-Key') or InUse('Bimba-Tone') then
    Result := 'A Bimba plugin is in use. Close FL Studio (or your other music software), then run this setup again.';
end;
