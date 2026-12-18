; Inno Setup script for the HEM Windows installer.
; Built by the release workflow:  iscc /DAppVersion=x.y.z /DStage=<dir> /DOutDir=<dir>
;                                      /DIconFile=<hem.ico> hem.iss
; Per-user install by default (no admin rights needed); the user may choose all users.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{6F1C2A7E-4B8D-4E2A-9C3F-5D7A1B2C3E40}
AppName=HEM
AppVersion={#AppVersion}
AppVerName=HEM {#AppVersion}
AppPublisher=Harcorp Industries
AppPublisherURL=https://harcorp.ai
AppSupportURL=https://harcorp.ai
AppCopyright=Copyright (c) 2026 Harcorp Industries
VersionInfoCompany=Harcorp Industries
VersionInfoProductName=HEM
VersionInfoDescription=HEM installer
VersionInfoCopyright=Copyright (c) 2026 Harcorp Industries
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\HEM
DefaultGroupName=HEM
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
LicenseFile={#Stage}\LICENSE
SetupIconFile={#IconFile}
UninstallDisplayIcon={app}\hem.exe
OutputDir={#OutDir}
OutputBaseFilename=hem-v{#AppVersion}-windows-x86_64-setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; .hem project files open in HEM (docs/hem-format.md); the shell is told of the change
ChangesAssociations=yes

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{group}\HEM"; Filename: "{app}\hem.exe"; WorkingDir: "{userdocs}"
Name: "{group}\HEM examples"; Filename: "{app}\examples"
Name: "{autodesktop}\HEM"; Filename: "{app}\hem.exe"; WorkingDir: "{userdocs}"; Tasks: desktopicon

; .hem project files (docs/hem-format.md): the ProgID HEM.Project with its document icon and
; an Open verb that passes the file to hem.exe, which hands it to a HEM that already runs. In
; HKCU for a per-user install, HKLM for all users (HKA). The uninstaller removes the ProgID, the
; extension's link to it and the Open With entry. application/vnd.harcorp.hem is a vendor-tree
; media type name (RFC 6838) that is not registered with IANA.
[Registry]
Root: HKA; Subkey: "Software\Classes\.hem"; ValueType: string; ValueName: ""; ValueData: "HEM.Project"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKA; Subkey: "Software\Classes\.hem"; ValueType: string; ValueName: "Content Type"; ValueData: "application/vnd.harcorp.hem"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKA; Subkey: "Software\Classes\.hem\OpenWithProgids"; ValueType: string; ValueName: "HEM.Project"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKA; Subkey: "Software\Classes\HEM.Project"; ValueType: string; ValueName: ""; ValueData: "HEM project"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\HEM.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\hem-doc.ico"
Root: HKA; Subkey: "Software\Classes\HEM.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\hem.exe"" ""%1"""
Root: HKA; Subkey: "Software\Classes\Applications\hem.exe"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "HEM"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Applications\hem.exe\SupportedTypes"; ValueType: string; ValueName: ".hem"; ValueData: ""
Root: HKA; Subkey: "Software\Classes\Applications\hem.exe\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\hem.exe"" ""%1"""

[Run]
Filename: "{app}\hem.exe"; Description: "Launch HEM"; Flags: nowait postinstall skipifsilent
