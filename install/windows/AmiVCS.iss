; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Ronny Krueger
;
; Windows-Installer fuer AmiVCS (Inno Setup 7). Nicht direkt aufrufen:
; make_setup.sh stellt die Dateien zusammen und uebergibt
;   AppVer   Version (aus cloudcore/version.h)
;   Stage    Ordner mit gui/, cli/, docs/, licenses/
;
; Jedes Programm ist eine eigene Komponente, keines ist Pflicht. amivcs.exe
; liegt in {app}\cli, damit der PATH-Eintrag nicht die Qt-DLLs aus {app}
; fuer andere Programme sichtbar macht.

#ifndef AppVer
  #error AppVer fehlt -- bitte make_setup.sh benutzen
#endif
#ifndef Stage
  #error Stage fehlt -- bitte make_setup.sh benutzen
#endif

[Setup]
; Die AppId nie aendern: daran erkennt Setup eine vorhandene Installation
AppId={{D7A0E780-E500-4728-9AB4-9FFD2F2E8453}
AppName=AmiVCS
AppVersion={#AppVer}
AppVerName=AmiVCS {#AppVer}
AppPublisher=Ronny Krueger
AppPublisherURL=https://github.com/dangelrk/AmiVCS
AppSupportURL=https://github.com/dangelrk/AmiVCS/issues
AppCopyright=Copyright (C) 2026 Ronny Krueger
VersionInfoVersion={#AppVer}
DefaultDirName={autopf}\AmiVCS
DefaultGroupName=AmiVCS
DisableProgramGroupPage=yes
DisableDirPage=no
DisableWelcomePage=no
LicenseFile={#Stage}\licenses\LICENSE.txt
; ohne Adminrechte fuer den aktuellen Benutzer, auf Wunsch fuer alle
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
ChangesEnvironment=yes
ChangesAssociations=yes
CloseApplications=yes
RestartApplications=no
UninstallDisplayName=AmiVCS
UninstallDisplayIcon={app}\amivcs.ico
SetupIconFile={#Stage}\amivcs.ico
WizardStyle=modern dynamic
Compression=lzma2/max
SolidCompression=yes
OutputBaseFilename=AmiVCS-Setup-{#AppVer}

[Languages]
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
de.TypeFull=Alles installieren
en.TypeFull=Install everything
de.TypeGui=Nur die grafische Oberfläche
en.TypeGui=Graphical interface only
de.TypeCli=Nur das Kommandozeilenprogramm
en.TypeCli=Command line tool only
de.TypeCustom=Benutzerdefiniert
en.TypeCustom=Custom
de.CompGui=AmiVCS GUI – grafische Oberfläche
en.CompGui=AmiVCS GUI – graphical interface
de.CompCli=amivcs – Kommandozeilenprogramm
en.CompCli=amivcs – command line tool
de.CompDocs=Handbuch
en.CompDocs=Manual
de.CompDocsDe=Deutsch
en.CompDocsDe=German
de.CompDocsEn=Englisch
en.CompDocsEn=English
de.GroupStart=Einträge im Startmenü:
en.GroupStart=Start menu entries:
de.GroupDesk=Symbole auf dem Desktop:
en.GroupDesk=Desktop icons:
de.GroupMisc=Weitere Optionen:
en.GroupMisc=More options:
de.NamePrompt=AmiVCS Eingabeaufforderung
en.NamePrompt=AmiVCS Command Prompt
de.NameManualDe=AmiVCS Handbuch
en.NameManualDe=AmiVCS Handbuch (German)
de.NameManualEn=AmiVCS Manual (Englisch)
en.NameManualEn=AmiVCS Manual
de.NameUninstall=AmiVCS deinstallieren
en.NameUninstall=Uninstall AmiVCS
de.TaskManual=Handbuch
en.TaskManual=Manual
de.TaskContext=„Mit AmiVCS öffnen“ ins Kontextmenü von Ordnern aufnehmen
en.TaskContext=Add "Open with AmiVCS" to the context menu of folders
de.ContextMenu=Mit AmiVCS öffnen
en.ContextMenu=Open with AmiVCS
de.TaskPath=amivcs in den Suchpfad (PATH) aufnehmen
en.TaskPath=Add amivcs to the search path (PATH)
de.NothingSelected=Bitte mindestens eine Komponente auswählen.
en.NothingSelected=Please select at least one component.
de.StillRunning=%1 läuft noch. Bitte das Programm beenden und dann auf „Wiederholen“ klicken.
en.StillRunning=%1 is still running. Please quit it, then click "Retry".

[Types]
Name: "full"; Description: "{cm:TypeFull}"
Name: "gui"; Description: "{cm:TypeGui}"
Name: "cli"; Description: "{cm:TypeCli}"
Name: "custom"; Description: "{cm:TypeCustom}"; Flags: iscustom

[Components]
Name: "gui"; Description: "{cm:CompGui}"; Types: full gui
Name: "cli"; Description: "{cm:CompCli}"; Types: full cli
Name: "docs"; Description: "{cm:CompDocs}"; Types: full gui cli
Name: "docs\de"; Description: "{cm:CompDocsDe}"; Types: full gui cli
Name: "docs\en"; Description: "{cm:CompDocsEn}"; Types: full gui cli

[Tasks]
Name: "startgui"; Description: "AmiVCS GUI"; GroupDescription: "{cm:GroupStart}"; Components: gui
Name: "startprompt"; Description: "{cm:NamePrompt}"; GroupDescription: "{cm:GroupStart}"; Components: cli
Name: "startmanual"; Description: "{cm:TaskManual}"; GroupDescription: "{cm:GroupStart}"; Components: docs
Name: "startuninstall"; Description: "{cm:NameUninstall}"; GroupDescription: "{cm:GroupStart}"; Flags: unchecked
Name: "deskgui"; Description: "AmiVCS GUI"; GroupDescription: "{cm:GroupDesk}"; Components: gui; Flags: unchecked
Name: "contextmenu"; Description: "{cm:TaskContext}"; GroupDescription: "{cm:GroupMisc}"; Components: gui; Flags: unchecked
Name: "path"; Description: "{cm:TaskPath}"; GroupDescription: "{cm:GroupMisc}"; Components: cli; Flags: unchecked

; Aendern einer Installation: Abgewaehltes wieder entfernen (nur eigene,
; namentlich genannte Dateien -- der Ordner kann vom Benutzer stammen)
[InstallDelete]
Type: files; Name: "{app}\amivcs-gui.exe"; Components: not gui
Type: files; Name: "{app}\cli\amivcs.exe"; Components: not cli
Type: files; Name: "{app}\cli\config.example"; Components: not cli
Type: dirifempty; Name: "{app}\cli"; Components: not cli
Type: files; Name: "{app}\docs\AmiVCS-Handbuch.html"; Components: not docs\de
Type: files; Name: "{app}\docs\AmiVCS-Manual.html"; Components: not docs\en
Type: dirifempty; Name: "{app}\docs"; Components: not docs
#define FindHandle
#define FindResult
; Qt- und MinGW-DLLs, wenn die Oberflaeche nicht mehr gewaehlt ist
#sub EmitDllDelete
Type: files; Name: "{app}\{#FindGetFileName(FindHandle)}"; Components: not gui
#endsub
#for {FindHandle = FindResult = FindFirst(Stage + "\gui\*.dll", 0); FindResult; FindResult = FindNext(FindHandle)} EmitDllDelete
#sub EmitDirDelete
  #if (FindGetFileName(FindHandle) != ".") && (FindGetFileName(FindHandle) != "..")
Type: files; Name: "{app}\{#FindGetFileName(FindHandle)}\q*.dll"; Components: not gui
Type: dirifempty; Name: "{app}\{#FindGetFileName(FindHandle)}"; Components: not gui
  #endif
#endsub
#for {FindHandle = FindResult = FindFirst(Stage + "\gui\*", faDirectory); FindResult; FindResult = FindNext(FindHandle)} EmitDirDelete
Type: files; Name: "{group}\AmiVCS GUI.lnk"; Tasks: not startgui
; Namen haengen von der Sprache ab: immer weg, [Icons] legt sie neu an
Type: files; Name: "{group}\{cm:NamePrompt}.lnk"
Type: files; Name: "{group}\{cm:NameManualDe}.lnk"
Type: files; Name: "{group}\{cm:NameManualEn}.lnk"
Type: files; Name: "{group}\{cm:NameUninstall}.lnk"
Type: files; Name: "{autodesktop}\AmiVCS GUI.lnk"; Tasks: not deskgui

[Files]
Source: "{#Stage}\amivcs.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Stage}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion recursesubdirs
Source: "{#Stage}\gui\*"; DestDir: "{app}"; Components: gui; Flags: ignoreversion recursesubdirs
Source: "{#Stage}\cli\amivcs.exe"; DestDir: "{app}\cli"; Components: cli; Flags: ignoreversion
Source: "{#Stage}\cli\config.example"; DestDir: "{app}\cli"; Components: cli; Flags: ignoreversion
Source: "{#Stage}\docs\AmiVCS-Handbuch.html"; DestDir: "{app}\docs"; Components: docs\de; Flags: ignoreversion
Source: "{#Stage}\docs\AmiVCS-Manual.html"; DestDir: "{app}\docs"; Components: docs\en; Flags: ignoreversion

; Die Oberflaeche oeffnet das Arbeitsverzeichnis; nur im Benutzerordner
; fragt sie nach einem Repository (main.cpp). Deshalb WorkingDir.
[Icons]
Name: "{group}\AmiVCS GUI"; Filename: "{app}\amivcs-gui.exe"; WorkingDir: "%USERPROFILE%"; Tasks: startgui
Name: "{group}\{cm:NamePrompt}"; Filename: "{cmd}"; Parameters: "/k ""set ""PATH={app}\cli;%PATH%"" & title AmiVCS"""; WorkingDir: "%USERPROFILE%"; IconFilename: "{app}\amivcs.ico"; Tasks: startprompt
Name: "{group}\{cm:NameManualDe}"; Filename: "{app}\docs\AmiVCS-Handbuch.html"; Components: docs\de; Tasks: startmanual
Name: "{group}\{cm:NameManualEn}"; Filename: "{app}\docs\AmiVCS-Manual.html"; Components: docs\en; Tasks: startmanual
Name: "{group}\{cm:NameUninstall}"; Filename: "{uninstallexe}"; Tasks: startuninstall
Name: "{autodesktop}\AmiVCS GUI"; Filename: "{app}\amivcs-gui.exe"; WorkingDir: "%USERPROFILE%"; Tasks: deskgui

; Rechtsklick auf einen Ordner und auf die freie Flaeche darin. "%V\.":
; bei einem Laufwerk ist %V "D:\", der Backslash wuerde das
; Anfuehrungszeichen dahinter aufheben.
[Registry]
#sub EmitContext
Root: HKA; Subkey: "Software\Classes\{#Where}\shell"; ValueType: none; Flags: uninsdeletekeyifempty; Tasks: contextmenu
Root: HKA; Subkey: "Software\Classes\{#Where}\shell\AmiVCS"; ValueType: none; Flags: deletekey; Tasks: not contextmenu
Root: HKA; Subkey: "Software\Classes\{#Where}\shell\AmiVCS"; ValueType: string; ValueData: "{cm:ContextMenu}"; Flags: uninsdeletekey; Tasks: contextmenu
Root: HKA; Subkey: "Software\Classes\{#Where}\shell\AmiVCS"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\amivcs.ico"; Tasks: contextmenu
Root: HKA; Subkey: "Software\Classes\{#Where}\shell\AmiVCS\command"; ValueType: string; ValueData: """{app}\amivcs-gui.exe"" ""%V\."""; Tasks: contextmenu
#endsub
#define Where "Directory"
#expr EmitContext
#define Where "Directory\Background"
#expr EmitContext

[Run]
Filename: "{app}\amivcs-gui.exe"; Description: "{cm:LaunchProgram,AmiVCS GUI}"; WorkingDir: "{%USERPROFILE}"; Components: gui; Flags: nowait postinstall skipifsilent unchecked

[Code]
{ ---- PATH: Benutzer oder System, je nach Installationsart ---- }

function EnvRoot: Integer;
begin
  if IsAdminInstallMode then Result := HKEY_LOCAL_MACHINE
  else Result := HKEY_CURRENT_USER;
end;

function EnvKey: String;
begin
  if IsAdminInstallMode then
    Result := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
  else
    Result := 'Environment';
end;

{ entfernt Dir aus der Liste, alle anderen Eintraege bleiben unveraendert }
function WithoutDir(const List, Dir: String): String;
var
  Rest, Item: String;
  P: Integer;
  First: Boolean;
begin
  Result := '';
  First := True;
  Rest := List + ';';
  repeat
    P := Pos(';', Rest);
    if P = 0 then break;
    Item := Copy(Rest, 1, P - 1);
    Delete(Rest, 1, P);
    if CompareText(RemoveBackslash(Item), Dir) <> 0 then begin
      if not First then Result := Result + ';';
      Result := Result + Item;
      First := False;
    end;
  until False;
end;

procedure UpdatePath(Add: Boolean);
var
  Old, New, Dir: String;
begin
  Dir := ExpandConstant('{app}\cli');
  if not RegQueryStringValue(EnvRoot, EnvKey, 'Path', Old) then begin
    { vorhanden, aber nicht lesbar: nicht anfassen }
    if RegValueExists(EnvRoot, EnvKey, 'Path') then exit;
    Old := '';
  end;
  New := WithoutDir(Old, Dir);
  if Add then begin
    if CompareText(New, Old) <> 0 then exit;   { steht schon drin }
    { auch hinter ein ';' am Ende: so stellt das Entfernen den alten Wert
      zeichengenau wieder her }
    if New <> '' then New := New + ';';
    New := New + Dir;
  end;
  if New <> Old then
    if not RegWriteExpandStringValue(EnvRoot, EnvKey, 'Path', New) then
      Log('PATH konnte nicht geschrieben werden');
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    UpdatePath(WizardIsTaskSelected('path'));
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if (CurPageID = wpSelectComponents) and (WizardSelectedComponents(False) = '') then begin
    SuppressibleMsgBox(CustomMessage('NothingSelected'), mbError, MB_OK, IDOK);
    Result := False;
  end;
end;

{ ---- Deinstallation ---- }

{ eine laufende .exe laesst sich nicht zum Schreiben oeffnen }
function InUse(const FileName: String): Boolean;
var
  F: TFileStream;
begin
  Result := False;
  if not FileExists(FileName) then exit;
  try
    F := TFileStream.Create(FileName, fmOpenReadWrite);
    F.Free;
  except
    Result := True;
  end;
end;

function WaitClosed(const Exe, Name: String): Boolean;
begin
  Result := True;
  while InUse(ExpandConstant('{app}\') + Exe) do
    if SuppressibleMsgBox(FmtMessage(CustomMessage('StillRunning'), [Name]),
                          mbError, MB_RETRYCANCEL, IDCANCEL) <> IDRETRY then begin
      Result := False;
      exit;
    end;
end;

function InitializeUninstall: Boolean;
begin
  Result := WaitClosed('amivcs-gui.exe', 'AmiVCS GUI') and
            WaitClosed('cli\amivcs.exe', 'amivcs');
end;

{ %USERPROFILE%\.amivcsconfig und alle Repositorys bleiben erhalten }
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    UpdatePath(False);
end;
