; Inno Setup script for ClipItTo. Packs the output of `cmake --install` into a per-user
; installer (no admin rights needed).
;   iscc /DStageDir=C:\path\to\stage /DAppVersion=0.1.0 [/DOutputDir=...] clipitto.iss

#ifndef StageDir
  #error Define StageDir: the directory produced by "cmake --install build/windows --prefix <absolute dir>"
#endif
#ifndef AppVersion
  #define AppVersion "1.11.0"
#endif
#ifndef OutputDir
  #define OutputDir "Output"
#endif

[Setup]
AppId={{8C4D2B7E-5A61-4F0B-9E3C-2D7F1A6B9C40}
AppName=ClipItTo
AppVersion={#AppVersion}
AppPublisher=NiMiZ
AppPublisherURL=https://github.com/NiMiZ/ClipItTo
DefaultDirName={autopf}\ClipItTo
DefaultGroupName=ClipItTo
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
OutputDir={#OutputDir}
OutputBaseFilename=ClipItTo-{#AppVersion}-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupIconFile=ClipItTo.ico
UninstallDisplayIcon={app}\bin\clipitto-daemon.exe
UninstallDisplayName=ClipItTo
; Version metadata of the setup exe itself (code signing services require it); AppVersion is X.Y.Z.
VersionInfoVersion={#AppVersion}.0
VersionInfoProductName=ClipItTo
VersionInfoProductVersion={#AppVersion}
VersionInfoCompany=NiMiZ
VersionInfoDescription=ClipItTo setup
VersionInfoCopyright=Copyright (C) 2026 NiMiZ. Licensed under the GPL-3.0.

[Messages]
; Say plainly what the installer does with a running ClipItTo (it quits it, see StopClipItTo below), so nobody has to
; close it by hand first.
WelcomeLabel2=This will install [name/ver] on your computer.%n%nIf ClipItTo is running, the installer closes it first (no need to quit it yourself) and offers to start it again at the end.
ReadyLabel2a=Click Install to continue. A running ClipItTo is closed first. Click Back if you want to review or change any settings.
ConfirmUninstall=Remove %1 and all of its components? A running ClipItTo is closed first. Your history and settings are kept.

[Tasks]
Name: autostart; Description: "Start ClipItTo when I sign in"; GroupDescription: "Startup:"

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{group}\ClipItTo"; Filename: "{app}\bin\clipitto-daemon.exe"
Name: "{autostartup}\ClipItTo"; Filename: "{app}\bin\clipitto-daemon.exe"; Parameters: "--background"; Tasks: autostart

[Run]
Filename: "{app}\bin\clipitto-daemon.exe"; Description: "Start ClipItTo now"; Flags: nowait postinstall skipifsilent

[Code]
// Is clipitto-daemon.exe running? `find` ends with 0 when tasklist's answer contains the name.
function DaemonIsRunning: Boolean;
var
  ResultCode: Integer;
begin
  Result := Exec(ExpandConstant('{cmd}'),
    '/C tasklist /FI "IMAGENAME eq clipitto-daemon.exe" /NH | find /I "clipitto-daemon.exe"',
    '', SW_HIDE, ewWaitUntilTerminated, ResultCode) and (ResultCode = 0);
end;

// Stop a running ClipItTo so its files can be replaced or removed: ask it to quit, give it a few seconds, then end it.
// (A daemon busy with a stuck translation, or one started from another folder, may not quit on its own.)
procedure StopClipItTo;
var
  ResultCode, I: Integer;
begin
  if FileExists(ExpandConstant('{app}\bin\clipitto.exe')) then
    Exec(ExpandConstant('{app}\bin\clipitto.exe'), '--quit', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  for I := 1 to 10 do
  begin
    if not DaemonIsRunning then
      Break;
    Sleep(500);
  end;
  if DaemonIsRunning then
  begin
    Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /T /IM clipitto-daemon.exe', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
    Sleep(1000);
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  StopClipItTo;
  Result := '';
end;

// Windows' own Win+V is off while it is ClipItTo's shortcut (WindowsClipboardKey.cpp): give it back, unless the user had
// turned it off themselves (no marker). Counts from the next sign-in.
procedure GiveWinVBack;
var
  Marker: Cardinal;
  Letters: String;
  I: Integer;
begin
  if not (RegQueryDWordValue(HKEY_CURRENT_USER, 'Software\ClipItTo', 'WinVTurnedOff', Marker) and (Marker = 1)) then
    Exit;
  if RegQueryStringValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced', 'DisabledHotkeys', Letters) then
  begin
    for I := Length(Letters) downto 1 do
      if (Letters[I] = 'V') or (Letters[I] = 'v') then
        Delete(Letters, I, 1);
    if Letters = '' then
      RegDeleteValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced', 'DisabledHotkeys')
    else
      RegWriteStringValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced', 'DisabledHotkeys', Letters);
  end;
  RegDeleteValue(HKEY_CURRENT_USER, 'Software\ClipItTo', 'WinVTurnedOff');
  RegDeleteKeyIfEmpty(HKEY_CURRENT_USER, 'Software\ClipItTo');
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    GiveWinVBack;
end;

function InitializeUninstall: Boolean;
begin
  StopClipItTo;
  Result := True;
end;
