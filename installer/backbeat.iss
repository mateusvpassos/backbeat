; Instalador do Backbeat Studio (Inno Setup 6), por usuário, sem administrador.
; Uso: ISCC /DVersao=2.0.0 installer\backbeat.iss   (depois do scripts\build.ps1; sai em out\)
#ifndef Versao
  #error Passe a versão: ISCC /DVersao=x.y.z
#endif
#define Nome "Backbeat Studio"
#define Build "..\build\Backbeat_artefacts\Release"

[Setup]
AppId={{6C1B7C0E-6E0B-4B57-9C3B-6A5D3B0E2F41}
AppName={#Nome}
AppVersion={#Versao}
AppPublisher=mateusvpassos
AppPublisherURL=https://github.com/mateusvpassos/backbeat
AppSupportURL=https://github.com/mateusvpassos/backbeat/issues
DefaultDirName={localappdata}\Programs\{#Nome}
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Captura do áudio por programa: Windows 10 2004.
MinVersion=10.0.19041
LicenseFile=..\LICENSE
UninstallDisplayIcon={app}\{#Nome}.exe
UninstallDisplayName={#Nome}
VersionInfoVersion={#Versao}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
OutputDir=..\out
OutputBaseFilename=Backbeat-Studio-Setup-{#Versao}

[Languages]
Name: "ptbr"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[InstallDelete]
Type: filesandordirs; Name: "{app}\samples"
Type: filesandordirs; Name: "{app}\songs"

[Files]
Source: "{#Build}\{#Nome}.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\assets\samples\*"; DestDir: "{app}\samples"; Flags: ignoreversion recursesubdirs
Source: "..\assets\songs\*"; DestDir: "{app}\songs"; Flags: ignoreversion recursesubdirs
Source: "..\README.md"; DestDir: "{app}"; DestName: "LEIA-ME.md"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\THIRD-PARTY-NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{userprograms}\{#Nome}"; Filename: "{app}\{#Nome}.exe"; WorkingDir: "{app}"
Name: "{userdesktop}\{#Nome}"; Filename: "{app}\{#Nome}.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#Nome}.exe"; Description: "{cm:LaunchProgram,{#Nome}}"; Flags: nowait postinstall skipifsilent
