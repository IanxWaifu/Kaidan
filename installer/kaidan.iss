; Kaidan TCG — Windows installer (Inno Setup 6)
;
; Build it with installer\build_installer.ps1, which signs the game, compiles
; this script, then signs the finished setup. To build by hand:
;     ISCC.exe /DAppVersion=0.1.0 installer\kaidan.iss
;
; ── Where the game goes, and why ─────────────────────────────────────────────
; Kaidan writes next to itself: configs, decks, replays, boards, the thumbnail cache,
; synced card repositories, card editor exports. Program Files is read-only for
; a normal user, so the game is installed PER USER, into
;     %LOCALAPPDATA%\Programs\Kaidan TCG
; (the same place Discord, VS Code and most launchers use). No admin prompt,
; and every folder the game writes to stays writable.
;
; ── Updates ──────────────────────────────────────────────────────────────────
; Running a newer setup over an existing install upgrades it in place. AppId
; below must NEVER change — it is how Windows knows a new setup is the same
; game. Only files the installer ships are replaced; the player's decks,
; replays, saved boards, settings, profile and synced repositories are never touched, and
; uninstalling leaves them behind too.

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#define AppName      "Kaidan TCG"
#define AppExe       "kaidan-client.exe"
#define Root         ".."

[Setup]
AppId={{D0038187-AE2D-4ACD-BBED-9ED0C82D38B8}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Kaidan TCG
VersionInfoVersion={#AppVersion}
VersionInfoProductName={#AppName}
VersionInfoDescription={#AppName} Setup

; Per-user install (see the note at the top).
PrivilegesRequired=lowest
DefaultDirName={localappdata}\Programs\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
UsePreviousAppDir=yes

ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0

SetupIconFile={#Root}\assets\kaidan.ico
UninstallDisplayIcon={app}\bin\{#AppExe}
UninstallDisplayName={#AppName}
WizardStyle=modern

; Close a running copy of the game before replacing its files.
CloseApplications=yes
RestartApplications=no

; Code signing. build_installer.ps1 turns this on (with /DUseSignTool and a
; /Skaidan=... tool line) only when a certificate is configured; Inno then
; signs both the setup and the uninstaller it embeds.
#ifdef UseSignTool
SignTool=kaidan
SignedUninstaller=yes
#endif

OutputDir={#Root}\dist
OutputBaseFilename=KaidanTCG-Setup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
LZMANumBlockThreads=4

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Shortcuts:"

[Files]
; The game and its libraries.
Source: "{#Root}\bin\{#AppExe}"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#Root}\bin\*.dll";     DestDir: "{app}\bin"; Flags: ignoreversion
; The bot opponents (WindBot). Its logs are written on each run, never shipped.
; Keep this list in step with make_update.py.
Source: "{#Root}\bin\windbot\*"; DestDir: "{app}\bin\windbot"; \
    Excludes: "windbot_log.txt,bridge_log.txt,crash.log"; \
    Flags: ignoreversion recursesubdirs createallsubdirs
; The licence. Kaidan is AGPL-3.0 (it builds in ygopro-core and WindBot, both
; AGPL-3.0), and the licence travels with every copy of the program.
Source: "{#Root}\LICENSE";         DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion

; Art, audio, fonts, UI. (The build-only resource script stays out.)
Source: "{#Root}\assets\*"; DestDir: "{app}\assets"; \
    Excludes: "kaidan.rc"; \
    Flags: ignoreversion recursesubdirs createallsubdirs

; Card data, scripts and pictures. `exports` is the card editor's output
; folder — that is the player's own work, never shipped. Nor is the card
; editor's test card (passcode 31514905, in kaidan-cdb.cdb): it is a scratch
; card, not part of the game. Nor is the card editor's settings file
; (.card_editor.cfg), which is each player's own. Nor are the *-test folders
; (cards being tried out) or a loose script\c999*.lua (a working copy of a
; repository card's script, which would override the repository's). Keep this
; list in step with make_update.py.
Source: "{#Root}\expansions\*"; DestDir: "{app}\expansions"; \
    Excludes: "exports,artwork,kaidan-cdb.cdb,c31514905.lua,31514905.*,.card_editor.cfg,*-test,\script\c999*.lua"; \
    Flags: ignoreversion recursesubdirs createallsubdirs

; Base engine strings (game data, so updates may replace it).
Source: "{#Root}\configs\strings.conf"; DestDir: "{app}\configs"; Flags: ignoreversion
Source: "{#Root}\configs\README.txt";   DestDir: "{app}\configs"; Flags: ignoreversion
; The online relay's address. Kept out of the (public) source, so it ships
; here; replaced on update, so a moved server reaches every player. A player
; who points the game at another server keeps that in player.cfg instead.
Source: "{#Root}\configs\relay.cfg";    DestDir: "{app}\configs"; Flags: ignoreversion

; No repositories/sync.cfg: the game asks on first launch which community
; repositories to install (ui/repo_install), so nothing is added unasked.

; Player data — settings, profile, decks, replays, LAN address — is created by
; the game on first run and is deliberately NOT shipped from this PC.

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\bin\{#AppExe}"; WorkingDir: "{app}"
Name: "{autodesktop}\{#AppName}";  Filename: "{app}\bin\{#AppExe}"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\bin\{#AppExe}"; WorkingDir: "{app}"; Description: "Launch {#AppName}"; \
    Flags: nowait postinstall skipifsilent

[UninstallDelete]
; Only things the game can rebuild by itself: the thumbnail cache and logs.
Type: filesandordirs; Name: "{app}\cache"
Type: files;          Name: "{app}\engine_log*.txt"
Type: files;          Name: "{app}\kaidan_core_diag.txt"
