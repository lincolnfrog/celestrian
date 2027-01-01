; Inno Setup script for Celestrian (docs/tasks.md B8).
; Driven by scripts\package_windows.cmd, which passes AppVersion and
; SourceExe. The ui\ folder ships beside the exe exactly as the build's
; POST_BUILD copy lays it out (the app serves its WebView from there).

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceExe
  #define SourceExe "..\build\Celestrian_artefacts\Release\Celestrian.exe"
#endif
#ifndef SourceUiDir
  #define SourceUiDir "..\build\Celestrian_artefacts\Release\ui"
#endif

[Setup]
AppId={{7C2E5B3A-1F8D-4E66-9C0B-2D5A6E7F8A91}
AppName=Celestrian
AppVersion={#AppVersion}
VersionInfoVersion={#AppVersion}
AppPublisher=Celestrian
DefaultDirName={autopf}\Celestrian
DefaultGroupName=Celestrian
OutputDir=..\dist
OutputBaseFilename=Celestrian-{#AppVersion}-windows-setup
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
LicenseFile=..\LICENSE
UninstallDisplayIcon={app}\Celestrian.exe
#ifdef SignBuild
SignTool=signtool
SignedUninstaller=yes
#endif

[Files]
Source: "{#SourceExe}"; DestDir: "{app}"; Flags: ignoreversion
; The runtime-only UI bundle next to the exe (see cmake/stage_ui.cmake).
Source: "{#SourceUiDir}\*"; DestDir: "{app}\ui"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\Celestrian"; Filename: "{app}\Celestrian.exe"
Name: "{autodesktop}\Celestrian"; Filename: "{app}\Celestrian.exe"; Tasks: desktopicon

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Additional icons:"

[Run]
; Launch unelevated so Explorer drag-and-drop works (UIPI) and the app runs
; with normal user permissions.
Filename: "{app}\Celestrian.exe"; Description: "Launch Celestrian"; Flags: nowait postinstall skipifsilent runasoriginaluser

[Code]
function HasWebView2Runtime(): Boolean;
var
  Version: String;
begin
  Result :=
    (RegQueryStringValue(HKLM, 'SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', Version) and (Version <> '') and (Version <> '0.0.0.0')) or
    (RegQueryStringValue(HKLM, 'SOFTWARE\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', Version) and (Version <> '') and (Version <> '0.0.0.0')) or
    (RegQueryStringValue(HKCU, 'Software\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', Version) and (Version <> '') and (Version <> '0.0.0.0'));
end;

function InitializeSetup(): Boolean;
begin
  Result := True;
  if not HasWebView2Runtime() then
  begin
    if MsgBox(
      'Celestrian requires the Microsoft Edge WebView2 Runtime, which does not appear to be installed.' + #13#10 + #13#10 +
      'Download it from https://developer.microsoft.com/microsoft-edge/webview2/ before launching Celestrian.' + #13#10 + #13#10 +
      'Continue installing Celestrian anyway?',
      mbConfirmation, MB_YESNO) = IDNO then
      Result := False;
  end;
end;
