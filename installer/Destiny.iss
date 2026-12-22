; Inno Setup 6 script for the Windows installer of Destiny.
;
; Build (after `cmake --install build/windows-msvc-release --prefix <absolute path>\dist\Destiny`):
;   iscc /DAppVersion=0.35.0 installer\Destiny.iss
; Output: dist\installer\Destiny-<version>-setup-x64.exe
;
; Inno Setup is free, also for commercial use (Inno Setup License). Only its
; small setup runtime ends up in the installer; see LICENSES.md.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#define AppName "Destiny"
#define AppExe "Destiny.exe"

[Setup]
; Never change AppId: Windows uses it to find an installed Destiny for updates/uninstall.
AppId={{8E3B7B1C-5E3C-4C8F-9B6A-2D4F0A9C1E77}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Destiny
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
; Per-user install without admin rights is offered as well.
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir=..\dist\installer
OutputBaseFilename={#AppName}-{#AppVersion}-setup-x64
SetupIconFile=..\resources\destiny.ico
UninstallDisplayIcon={app}\{#AppExe}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=yes

[Languages]
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "association"; Description: "Destiny プロジェクト（.destiny）を Destiny で開く"; GroupDescription: "ファイルの関連付け:"

[Files]
; Everything `cmake --install` produced: Destiny.exe, Qt and FFmpeg DLLs, plugins, licenses\.
Source: "..\dist\Destiny\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.destiny"; ValueType: string; ValueName: ""; ValueData: "Destiny.Project"; Flags: uninsdeletevalue; Tasks: association
Root: HKA; Subkey: "Software\Classes\Destiny.Project"; ValueType: string; ValueName: ""; ValueData: "Destiny プロジェクト"; Flags: uninsdeletekey; Tasks: association
Root: HKA; Subkey: "Software\Classes\Destiny.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExe},0"; Tasks: association
Root: HKA; Subkey: "Software\Classes\Destiny.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: association

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
