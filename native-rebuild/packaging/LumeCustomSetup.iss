#ifndef StageDir
#define StageDir "..\..\build-artifacts\native-rebuild\custom-stage"
#endif
#ifndef AppStageDir
#define AppStageDir StageDir + "\app"
#endif
#ifndef OutputDir
#define OutputDir "..\..\build-artifacts\release-packages"
#endif
#ifndef OutputBaseFilename
#define OutputBaseFilename "LumeCustomSetup-1.1.6-win64"
#endif
#ifndef IconFile
#define IconFile "..\..\native-rebuild\packaging\lume.ico"
#endif
#ifndef ShutdownHelperFile
#define ShutdownHelperFile StageDir + "\LumeSetupShutdown.exe"
#endif

[Setup]
AppId={{9C4D1E2A-7B3F-4E91-9A20-5D8E7F6B4C01}
AppName=LumeCustom
AppVersion=1.1.6
AppPublisher=7qisui (Based on Lume Desktop)
AppPublisherURL=https://github.com/7qisui/LumeCustom
AppSupportURL=https://github.com/7qisui/LumeCustom/issues
AppUpdatesURL=https://github.com/7qisui/LumeCustom/releases
DefaultDirName={autopf}\LumeCustom
UsePreviousAppDir=yes
UsePreviousTasks=yes
UninstallLogMode=overwrite
DefaultGroupName=LumeCustom
DisableProgramGroupPage=yes
OutputDir={#OutputDir}
OutputBaseFilename={#OutputBaseFilename}
SetupIconFile={#IconFile}
UninstallDisplayIcon={app}\LumeShell.exe
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
DisableDirPage=no
DirExistsWarning=no
CloseApplications=no
RestartApplications=no
LanguageDetectionMethod=uilanguage
ShowLanguageDialog=auto
VersionInfoVersion=1.1.6.0
VersionInfoCompany=7qisui
VersionInfoDescription=LumeCustom Windows Desktop Setup
VersionInfoProductName=LumeCustom
VersionInfoProductVersion=1.1.6

[Languages]
Name: "chinesesimp"; MessagesFile: "{#SourcePath}\installer-languages\ChineseSimplified.isl"

[Dirs]
Name: "{app}\Wallpapers"; Permissions: users-modify; Flags: uninsneveruninstall
Name: "{app}\Data"; Permissions: users-modify; Flags: uninsneveruninstall

[Files]
Source: "{#ShutdownHelperFile}"; DestDir: "{tmp}"; DestName: "LumeSetupShutdown.exe"; Flags: dontcopy
Source: "{#AppStageDir}\LumeShell.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\LumeGlass.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\LumeGlass.NOTICE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\LumeMinimizeHost32.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\LumeMinimizeHost64.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\LumeMinimizeHook32.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\LumeMinimizeHook64.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\LumeMinimize.NOTICE.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\LumeMinimize.SOURCES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\WebView2Loader.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\WebView2-LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\WebView2-NOTICE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\taskbar-runtime\*"; DestDir: "{app}\taskbar-runtime"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#AppStageDir}\ui\*"; DestDir: "{app}\ui"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#AppStageDir}\Assets\*"; DestDir: "{app}\Assets"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#AppStageDir}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#AppStageDir}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppStageDir}\THIRD-PARTY.md"; DestDir: "{app}"; Flags: ignoreversion

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "附加快捷方式："

[UninstallDelete]
Type: files; Name: "{app}\LumeMinimizeHook*.dll.*.old"

[Icons]
Name: "{group}\LumeCustom"; Filename: "{app}\LumeShell.exe"; WorkingDir: "{app}"; IconFilename: "{app}\LumeShell.exe"
Name: "{autodesktop}\LumeCustom"; Filename: "{app}\LumeShell.exe"; WorkingDir: "{app}"; IconFilename: "{app}\LumeShell.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\LumeShell.exe"; Description: "立即运行 LumeCustom"; Flags: postinstall nowait skipifsilent runasoriginaluser

[Code]
#include "installer_shutdown.iss"

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  RunCommand: String;
  ResultCode: Integer;
begin
  if CurUninstallStep = usUninstall then
  begin
    if RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Lume', RunCommand) then
    begin
      if CompareText(RunCommand, '"' + ExpandConstant('{app}\LumeShell.exe') + '" --tray-only') = 0 then
        RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Lume');
    end;
    Exec(ExpandConstant('{sys}\schtasks.exe'),
      '/Delete /TN "Lume Startup (' + GetUserNameString + ')" /F', '', SW_HIDE,
      ewWaitUntilTerminated, ResultCode);
  end;
end;
