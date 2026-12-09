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

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{group}\HEM"; Filename: "{app}\hem.exe"; WorkingDir: "{userdocs}"
Name: "{group}\HEM examples"; Filename: "{app}\examples"
Name: "{autodesktop}\HEM"; Filename: "{app}\hem.exe"; WorkingDir: "{userdocs}"; Tasks: desktopicon

[Run]
Filename: "{app}\hem.exe"; Description: "Launch HEM"; Flags: nowait postinstall skipifsilent
