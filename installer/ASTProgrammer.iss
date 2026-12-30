; Inno Setup script for AST Programmer (Inno Setup 6.5+ / 7).
;
; Build the portable release first, then compile this script:
;   .\build.ps1 -Deploy -Installer          (does both)
; or open this file in the Inno Setup IDE and press Compile.
;
; Paths are relative to this file, so the project can live anywhere.

#define MyAppExeFile   "ASTProgrammer.exe"
#define MyAppName      "AST Programmer"
#ifndef MyAppVersion
  #define MyAppVersion "1.1.0"
#endif
#define MyAppPublisher "Y. AlMustafa"
#define MyAppId        "CC1FD60A-1F5E-441F-80BB-3D6B2F6092AA"
#define DistDir        AddBackslash(SourcePath) + "..\dist\ASTProgrammer"

[Setup]
; AppId uniquely identifies this application: never reuse it for another product,
; and never change it between versions (upgrades are matched on it).
AppId={{{#MyAppId}}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppCopyright=Copyright (C) Y. AlMustafa
VersionInfoVersion={#MyAppVersion}
VersionInfoCompany={#MyAppPublisher}
VersionInfoProductName={#MyAppName}
VersionInfoDescription={#MyAppName} Setup
; Let the user pick "install for me only" (no admin) or "for all users"
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#SourcePath}\..\dist
OutputBaseFilename=ASTProgrammer-{#MyAppVersion}-Setup
SetupIconFile={#SourcePath}\..\resources\app.ico
UninstallDisplayIcon={app}\{#MyAppExeFile}
UninstallDisplayName={#MyAppName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern dynamic
DefaultDirName={autopf}\{#MyAppName}
DisableDirPage=no
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
; Close a running AST Programmer before replacing its files
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "startmenu"; Description: "Create a Start Menu shortcut"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
; The whole portable folder produced by build.ps1 -Deploy (GUI, astprog CLI, Qt runtime and plugins,
; licenses: licence texts of Qt and the GCC runtime, which must stay with their DLLs,
; and stm32pack: STM32 device files by STMicroelectronics with their licence, which must stay with them)
Source: "{#DistDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; NOTE: Don't use "Flags: ignoreversion" on any shared system files.

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeFile}"; Tasks: startmenu
Name: "{group}\{cm:UninstallProgram,{#MyAppName}}"; Filename: "{uninstallexe}"; Tasks: startmenu
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeFile}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeFile}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent

[Code]
const
  MyAppUninstallKey = '{{#MyAppId}}_is1';

function GetUninstallString(): String;
var
  sUnInstPath: String;
  sUnInstallString: String;
begin
  sUnInstPath := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' + MyAppUninstallKey;
  sUnInstallString := '';
  if not RegQueryStringValue(HKLM, sUnInstPath, 'UninstallString', sUnInstallString) then
    RegQueryStringValue(HKCU, sUnInstPath, 'UninstallString', sUnInstallString);
  Result := sUnInstallString;
end;

function IsAppInstalled(): Boolean;
begin
  Result := (GetUninstallString() <> '');
end;

function InitializeSetup(): Boolean;
begin
  Result := True;
  if IsAppInstalled() and not WizardSilent() then
  begin
    if MsgBox(
      '{#MyAppName} is already installed on this system.' + #13#13 +
      'Click OK to update/reinstall (existing files will be overwritten).' + #13 +
      'Click Cancel to abort setup.',
      mbConfirmation, MB_OKCANCEL) = IDCANCEL then
      Result := False;
  end;
end;
