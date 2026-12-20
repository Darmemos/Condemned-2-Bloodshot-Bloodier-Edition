Bloodshot  /  MP v1.0.0  /  Windows x64 0.4.4 US

Close the game. Extract the ZIP into the Bloodier Edition 0.4.4 folder that
contains assets and game. Multiplayer and game should be side by side.
When upgrading, merge folders and replace matching files. Keep your saves.
Open Multiplayer\Play Multiplayer.cmd and leave the console open.
All players should use this build.

The launcher uses the base game's archives and stores only the changes.
After preparation, it automatically checks for older full multiplayer
caches in Multiplayer\Data. This may take a few minutes on the first run.
Only complete, known caches with matching file hashes are removed.
An unrecognized folder, extra file or changed content skips that cache.
You can still play if cleanup is skipped. Never delete Data or assets.
The cleanup leaves your saves, settings and remembered sign-in alone.

In Multiplayer open the Guide with Home. Use Sign In With Existing Profile
or Create New Profile. Choose a saved gamertag next time. Use only a
RexLiveless password. Never use a Microsoft or Xbox password here.
This unofficial build contacts rexliveless.xyz over HTTPS for account
actions. It remembers the session using Windows user protection in
%LOCALAPPDATA%\BloodshotMP\rexliveless-v1.bin, outside this folder.
Sign out in the Guide before sharing a PC. To forget the session locally
with the game closed, remove that file. An expired login can be renewed
using your existing account. Do not share installed files or tokens.

Matchmaking uses a separate community relay with a temporary match ID.
The relay receives your gamertag and connection IP. The name is visible
in matches. Legacy clients can still claim names. The relay does not
independently verify ownership.

Choosing a built-in gamerpic updates your RexLiveless account. Wait for
confirmation before closing the game. Other PCs load the account picture
at sign-in. Old local choices are ignored. Select your old picture once
if you want to use it on the account.
The relay can be offline even if RexLiveless accepts the login.

Xbox LIVE > Player Match > Create Match or Quick Match.
Check Data\connection.txt to compare room numbers. Eight seats per room.
This is an unsigned community package. Inspect the command and scripts before
running. Keep security protections on. Verify the ZIP hash independently.

Includes Fit 5, multiplayer shadow fix where supported, kicks, combos and
parry changes. Thanks to linkssy2, Bloodier Edition contributors,
masterspike52, SolarCookies and RexLiveless contributors.
See Data/Notices and Data/LICENSE.txt.


Optional local combat diagnostics
Use Play Multiplayer.cmd for every match. At first launch choose Y to
record or N to skip. Pressing Enter leaves it off. The choice is saved
in Multiplayer\Diagnostics.txt. Edit it to on or off before starting.
The recorder saves trigger changes, combat events and packet timing.
No video, raw keystrokes, chat, passwords or automatic uploads.
The five latest automatic sessions stay in Multiplayer\CombatLogs
(up to 54 MB each). Copy any session you need to keep elsewhere.
For 1v1 analysis, both players opt in, exit normally and start a new
session to switch hosts. Only share the session folder with consent.
