; Pretty Suite Windows installer - Inno Setup 7 (64-bit installer mode).
; Build with scripts/build-windows-installer.ps1 or ISCC.exe /D... installer/windows/pretty-suite.iss.
#ifndef AppVersion
#define AppVersion "1.0.0"
#endif
#ifndef AppVersionNumeric
#define AppVersionNumeric "1.0.0.0"
#endif
#ifndef RepoRoot
#define RepoRoot "..\.."
#endif
#ifndef OutputDir
#define OutputDir RepoRoot + "\dist\release"
#endif

[Setup]
AppId={{9A1D6C4E-7B5F-4F1E-9C72-50B498E2D7A1}
AppName=Pretty Suite
AppVersion={#AppVersion}
AppVerName=Pretty Suite {#AppVersion}
AppPublisher=balrogbob
AppPublisherURL=https://github.com/balrogbob/prettysuite
AppSupportURL=https://github.com/balrogbob/prettysuite/issues
AppUpdatesURL=https://github.com/balrogbob/prettysuite/releases
VersionInfoVersion={#AppVersionNumeric}
VersionInfoProductVersion={#AppVersionNumeric}
VersionInfoProductName=Pretty Suite
VersionInfoDescription=Pretty Suite {#AppVersion} Windows x64 installer
VersionInfoCompany=balrogbob
DefaultDirName={autopf}\Pretty Suite
DefaultGroupName=Pretty Suite
DisableProgramGroupPage=yes
LicenseFile={#RepoRoot}\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=PrettySuite-Setup-{#AppVersion}-windows-x64
SetupIconFile={#RepoRoot}\icons\prettyhub.ico
UninstallDisplayIcon={app}\icons\prettyhub.ico
SetupArchitecture=x64
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
ChangesAssociations=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#RepoRoot}\bcpretty\bcpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\checksumpretty\checksumpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\datepretty\datepretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\diffpretty\diffpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\docpretty\docpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\dupretty\dupretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\editpretty\editpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\filepretty\filepretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\hexpretty\hexpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\jsonpretty\jsonpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\logpretty\logpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\mdpretty\mdpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\netpretty\netpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\paintpretty\paintpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\prettybox\prettybox.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\prettyhub\prettyhub.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\searchpretty\searchpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\sedpretty\sedpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\shellpretty\shellpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\shrinkpretty\shrinkpretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\slidepretty\slidepretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\tablepretty\tablepretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\toppretty\toppretty.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#RepoRoot}\README.md"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#RepoRoot}\ROADMAP.md"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#RepoRoot}\LICENSE"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#RepoRoot}\NOTICE"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#RepoRoot}\docs\INSTALL.md"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#RepoRoot}\docs\RELEASE.md"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#RepoRoot}\icons\*.png"; DestDir: "{app}\icons"; Flags: ignoreversion
Source: "{#RepoRoot}\icons\*.ico"; DestDir: "{app}\icons"; Flags: ignoreversion
Source: "{#RepoRoot}\bcpretty\README.md"; DestDir: "{app}\docs\apps\bcpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\checksumpretty\README.md"; DestDir: "{app}\docs\apps\checksumpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\datepretty\README.md"; DestDir: "{app}\docs\apps\datepretty"; Flags: ignoreversion
Source: "{#RepoRoot}\diffpretty\README.md"; DestDir: "{app}\docs\apps\diffpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\docpretty\README.md"; DestDir: "{app}\docs\apps\docpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\dupretty\README.md"; DestDir: "{app}\docs\apps\dupretty"; Flags: ignoreversion
Source: "{#RepoRoot}\editpretty\README.md"; DestDir: "{app}\docs\apps\editpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\filepretty\README.md"; DestDir: "{app}\docs\apps\filepretty"; Flags: ignoreversion
Source: "{#RepoRoot}\hexpretty\README.md"; DestDir: "{app}\docs\apps\hexpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\jsonpretty\README.md"; DestDir: "{app}\docs\apps\jsonpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\logpretty\README.md"; DestDir: "{app}\docs\apps\logpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\mdpretty\README.md"; DestDir: "{app}\docs\apps\mdpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\netpretty\README.md"; DestDir: "{app}\docs\apps\netpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\paintpretty\README.md"; DestDir: "{app}\docs\apps\paintpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\prettybox\README.md"; DestDir: "{app}\docs\apps\prettybox"; Flags: ignoreversion
Source: "{#RepoRoot}\prettyhub\README.md"; DestDir: "{app}\docs\apps\prettyhub"; Flags: ignoreversion
Source: "{#RepoRoot}\searchpretty\README.md"; DestDir: "{app}\docs\apps\searchpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\sedpretty\README.md"; DestDir: "{app}\docs\apps\sedpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\shellpretty\README.md"; DestDir: "{app}\docs\apps\shellpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\shrinkpretty\README.md"; DestDir: "{app}\docs\apps\shrinkpretty"; Flags: ignoreversion
Source: "{#RepoRoot}\slidepretty\README.md"; DestDir: "{app}\docs\apps\slidepretty"; Flags: ignoreversion
Source: "{#RepoRoot}\tablepretty\README.md"; DestDir: "{app}\docs\apps\tablepretty"; Flags: ignoreversion
Source: "{#RepoRoot}\toppretty\README.md"; DestDir: "{app}\docs\apps\toppretty"; Flags: ignoreversion

[Icons]
Name: "{group}\mdpretty - Markdown viewer"; Filename: "{app}\bin\mdpretty.exe"; IconFilename: "{app}\icons\mdpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\editpretty - Code editor"; Filename: "{app}\bin\editpretty.exe"; IconFilename: "{app}\icons\editpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\shrinkpretty - Archive manager"; Filename: "{app}\bin\shrinkpretty.exe"; IconFilename: "{app}\icons\shrinkpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\paintpretty - Paint"; Filename: "{app}\bin\paintpretty.exe"; IconFilename: "{app}\icons\paintpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\filepretty - File manager"; Filename: "{app}\bin\filepretty.exe"; IconFilename: "{app}\icons\filepretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\diffpretty - Diff and merge"; Filename: "{app}\bin\diffpretty.exe"; IconFilename: "{app}\icons\diffpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\hexpretty - Hex editor"; Filename: "{app}\bin\hexpretty.exe"; IconFilename: "{app}\icons\hexpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\searchpretty - Content search"; Filename: "{app}\bin\searchpretty.exe"; IconFilename: "{app}\icons\searchpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\dupretty - Disk usage explorer"; Filename: "{app}\bin\dupretty.exe"; IconFilename: "{app}\icons\dupretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\tablepretty - Tables and spreadsheets"; Filename: "{app}\bin\tablepretty.exe"; IconFilename: "{app}\icons\tablepretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\checksumpretty - Checksums and manifests"; Filename: "{app}\bin\checksumpretty.exe"; IconFilename: "{app}\icons\checksumpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\logpretty - Log viewer"; Filename: "{app}\bin\logpretty.exe"; IconFilename: "{app}\icons\logpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\toppretty - Process and system overview"; Filename: "{app}\bin\toppretty.exe"; IconFilename: "{app}\icons\toppretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\sedpretty - Find, replace and bulk rename"; Filename: "{app}\bin\sedpretty.exe"; IconFilename: "{app}\icons\sedpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\jsonpretty - JSON workbench"; Filename: "{app}\bin\jsonpretty.exe"; IconFilename: "{app}\icons\jsonpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\datepretty - Calendar, dates and stopwatch"; Filename: "{app}\bin\datepretty.exe"; IconFilename: "{app}\icons\datepretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\bcpretty - Calculator and units"; Filename: "{app}\bin\bcpretty.exe"; IconFilename: "{app}\icons\bcpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\netpretty - Sockets and HTTP"; Filename: "{app}\bin\netpretty.exe"; IconFilename: "{app}\icons\netpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\Pretty Hub - App launcher"; Filename: "{app}\bin\prettyhub.exe"; IconFilename: "{app}\icons\prettyhub.ico"; WorkingDir: "{userdocs}"
Name: "{group}\docpretty - Document editor"; Filename: "{app}\bin\docpretty.exe"; IconFilename: "{app}\icons\docpretty.ico"; WorkingDir: "{userdocs}"
Name: "{group}\slidepretty - Slide editor and presenter"; Filename: "{app}\bin\slidepretty.exe"; IconFilename: "{app}\icons\slidepretty.ico"; WorkingDir: "{userdocs}"
Name: "{autodesktop}\Pretty Suite"; Filename: "{app}\bin\prettyhub.exe"; IconFilename: "{app}\icons\prettyhub.ico"; WorkingDir: "{userdocs}"; Tasks: desktopicon
Name: "{group}\Pretty Suite documentation"; Filename: "{app}\docs\README.md"
Name: "{group}\Uninstall Pretty Suite"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\bin\prettyhub.exe"; Description: "{cm:LaunchProgram,Pretty Hub}"; Flags: nowait postinstall skipifsilent

