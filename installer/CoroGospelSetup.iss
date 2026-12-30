; Instalador de Coro Gospel (VST3) - Inno Setup 6
[Setup]
AppId={{010B7D88-9090-45A2-AD04-BDA1C27DC8EB}
AppName=Coro Gospel
AppVersion=0.4.0
AppPublisher=Emmanuel Almarales
DefaultDirName={commoncf64}\VST3
DisableDirPage=yes
DisableProgramGroupPage=yes
Uninstallable=yes
CreateUninstallRegKey=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir=Output
OutputBaseFilename=CoroGospel-Setup-0.4.0
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"

[Files]
Source: "..\build\CoroGospel_artefacts\Release\VST3\Coro Gospel.vst3\*"; DestDir: "{commoncf64}\VST3\Coro Gospel.vst3"; Flags: recursesubdirs createallsubdirs ignoreversion

[Messages]
spanish.FinishedLabel=Coro Gospel quedo instalado. En FL Studio ve a Options > Manage plugins > Find installed plugins.
