# Bloodier Edition 0.4.5

## One Play button on Windows

Choose **Play**, then select **Multiplayer** in the game. Press **Home** or **F10** to open the Guide and sign in with a RexLiveless profile. Choose **Xbox LIVE → Player Match**. One player selects **Create Match** and the other players choose **Quick Match** or **Custom Match**.

- Setup builds multiplayer combat, animation and character changes from your own game files. Play repairs missing or damaged multiplayer data automatically. No separate multiplayer download is needed.
- The community service, multiplayer combat changes and online display name activate in multiplayer. Back at the main menu, the game closes the connection and restores the local profile and campaign rules. You can resume a checkpoint without restarting.
- Signing in no longer sends the player back to the title screen. The lobby now uses each player's gamertag, fixing the duplicate-name error when both local profiles were called Player.
- RexLiveless handles friends, presence, messages, notifications, invitations, profile edits, game history, achievement sync and leaderboards. The community relay handles matchmaking, lobbies and gameplay.
- To invite a friend, host a Player Match and open **Social → Friends → Invite to Game** in the Guide. Your friend selects **Notifications → Join Game**. Both players need the same community room and an open public slot. For two players, set **Private Slots** to **0**. Check **Settings → Community relay** for the room number. You can choose a room before signing in.
- Windows includes the community multiplayer work by Darmemos from [PR #19](https://github.com/linkssy2/Condemned-2-Bloodshot-Bloodier-Edition/pull/19) and contributions from the RexLiveless team. See the [multiplayer guide](https://github.com/linkssy2/Condemned-2-Bloodshot-Bloodier-Edition/blob/v0.4.5/multiplayer/README.md) for service limits and optional local diagnostics.

Use a separate RexLiveless password. Never enter Microsoft or Xbox credentials. The community relay sees your gamertag and IP address. Sign out before sharing your Windows account. A saved login is shared by game copies running under the same Windows user.

## Achievements

Windows and experimental Linux now show an animated badge and play a chime for achievement unlocks. Linux retains its existing multiplayer implementation. The new community service integration is Windows only.

On Windows, the first RexLiveless profile to sync receives existing local unlocks. Other profiles sync new unlocks from their first sync onward. Local achievements remain available offline.

## Downloads

| Package | Use |
| --- | --- |
| Condemned2-BloodierEdition-0.4.5-Windows.zip | Windows x64 |
| Condemned2-BloodierEdition-0.4.5-Linux-experimental.tar.gz | Native Linux x86-64 with Vulkan |
| Condemned2-BloodierEdition-0.4.5-Source.zip | Source and build instructions |

Use **SHA256SUMS.txt** to check each download. For a fresh install, extract the entire package to a writable folder. Supply your own supported Xbox 360 ISO or complete extracted disc folder and matching title update. Choose **Prepare game**, then **Play**.

Back up saves and settings before upgrading. From 0.4.4, close the game and use **Check for updates → Install update** once this version is published. The launcher reuses verified game data and rebuilds the runtime. For local packages or an older launcher that cannot install the update, follow the [same-folder instructions](https://github.com/linkssy2/Condemned-2-Bloodshot-Bloodier-Edition/blob/v0.4.5/docs/INSTALL.md#upgrading-to-045).

## Testing limits

Two instrumented Windows clients on one PC used the public relay for unranked Custom Match, Quick Match and Guide invites on Burnback Alley. Both returned to Rock Bottom without relaunching. Both profiles read all five named leaderboards. The boards were empty. Score and achievement submissions were tested locally. Four unnamed cumulative boards remain read-only.

Separate physical networks, ranked play and voice chat remain unverified. Linux is experimental. Steam Deck hardware has not been tested.
