# Community multiplayer for Windows

Prepare your own supported US Xbox 360 disc and title update, then choose
**Play**. The same running game handles Single Player, Fight Club and
Multiplayer. No other game installation or multiplayer launcher is needed.

Selecting **Multiplayer** or **Instant Action** enables the community features.
Returning to the main menu restores the regular Guide and campaign rules.
The game uses your regular controls and graphics settings. Campaign saves stay
in the normal game folder. Community sign-in data and connection status use
`Multiplayer/Integrated`. The earlier preview's separate multiplayer game folder
is unused.

Select **Multiplayer** in the game, then press **Home** or **F10** to sign in
through the Guide. Change the extra shortcut in
`Multiplayer/GuideKey.txt` and restart. Sign in with a RexLiveless profile or
create one. Use a unique password. Never enter a Microsoft or Xbox password.
The Guide contacts rexliveless.xyz over HTTPS for account actions and built-in
gamerpic changes. Windows protects the remembered session for your Windows user
in `%LOCALAPPDATA%\BloodshotMP\rexliveless-v1.bin`. Sign out before sharing a PC.
If you're already signed out, choose **Forget Saved Profile** to remove the
remembered sign-in. An idle menu or solo lobby warns you before disconnecting
after five minutes. An active match with other players stays connected.

RexLiveless handles friends, messages, notifications, game invitations,
profile changes, online game history, achievements and leaderboards over HTTPS.
The community relay handles matchmaking, lobbies and gameplay. If the Guide
loses its connection to RexLiveless during a match, you can keep playing.

**Playing with a friend**

1. In the Guide, open **Social → Add Friend** and enter their gamertag.
   They can accept under **Friend Requests**. Both players must be online.
2. Choose **Xbox LIVE → Player Match → Create Match**. Leave a **public**
   slot open. For two players, set **Private Slots** to **0**. The community
   relay only lists games with an open public slot. An invite does not
   reserve that slot, so another player may join first.
3. Open **Social → Friends**, select their profile and choose **Invite to Game**.
   Your friend opens **Notifications**, selects the invitation and chooses
   **Join Game** from the Multiplayer menu.

Both players must be in the same community room. **Automatic** is the default.
Check **Settings → Community relay** in the Guide to see your room. If you land
in different rooms, return to the main menu, reopen Multiplayer and choose
the same numbered room on the sign-in screen before signing back in.

The first RexLiveless account to sync on this installation receives existing
unlocks. Other accounts sync new unlocks from their first sync onward.
The local achievement list remains available offline. The five named
leaderboards support scores. The client skips four unnamed cumulative views
because their totals cannot be represented by the supported score operations.

Choose Xbox LIVE → Player Match → Create Match or Quick Match. The community
relay sees your IP address and gamertag. Names are visible to other players and
the relay does not independently verify ownership. Each room has eight places.
Check `Multiplayer/Integrated/connection.txt` for the room or latest status.
RexLiveless sign-in and relay availability are independent.

Optional combat logging is off by default. Put `on` in `Multiplayer/Diagnostics.txt`
before starting to record local combat inputs, events and packet timing.
Set it to `off` to stop. The last five automatic recordings stay in
`Multiplayer/CombatLogs` (up to 54 MB each). Nothing is uploaded automatically.
Get player consent before sharing recordings.

## Building

Build the normal Windows release first. Run `tools\build_multiplayer.cmd` with
Python 3.12 on PATH or set C2_PYTHON to its executable. This compiles one Windows game host with the in-game mode switch.
Package that host with tools/package_launcher.py using
`--build out/build/multiplayer/native --multiplayer`.
Setup links a single game DLL and builds the multiplayer changes from the
player's verified Layer01 and Layer02 archives. It leaves both archives intact.
The Windows and source ZIPs contain the edit instructions. Neither build nor
setup needs the separate MP v1.0.0 download.

The launcher checks the generated files against the MP v1.0.0 hashes in
`moves.json` and `hands.json`. **Play** repairs a missing or damaged file in
`launcher/multiplayer` using the installed archives. Keep that cache local.

Based on Darmemos' [PR #19](https://github.com/linkssy2/Condemned-2-Bloodshot-Bloodier-Edition/pull/19)
at d301b2166316d3960b6daa289492a2f4ba0c2ca6, adapted for Bloodier Edition.
Thanks to linkssy2, masterspike52, SolarCookies, Bloodier Edition contributors
and RexLiveless contributors. See the licenses shipped under support/licenses.
