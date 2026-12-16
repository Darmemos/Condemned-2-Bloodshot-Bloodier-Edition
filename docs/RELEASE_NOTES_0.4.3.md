# Version 0.4.3

## Updating from an existing installation

**Use a manual package update for locally supplied 0.4.3 packages and when upgrading from public 0.4.1.** The public 0.4.1 updater rejects `recomplauncher.json` before replacing anything. Do not remove that file or disable validation. A 0.4.2 or newer launcher can offer a compatible release through **Check for updates** after publication. Local build packages are not discovered there.

1. Quit the game and close the launcher. Back up your saves and settings: `game/hdd/` and `game/settings.toml` on Windows, or `hdd/` and `settings.toml` on Linux.
2. Merge the matching platform archive's top-level folder **contents into your existing installation**, replacing matching package files. Do not nest the versioned folder or mirror/delete the installation. Extract Linux packages on Linux and preserve executable permissions.
3. Keep `assets/`, `launcher/` installation state, saves and settings in place. Open the updated launcher and choose **Prepare game**. Valid installed game data is reused, then shaders and game code are rebuilt. The original ISO, extracted source folder and title update are only needed again if installed data is missing or damaged, or you select different sources.

If copying is interrupted, repeat the complete package copy with both applications closed. Manual replacement has no automatic rollback. Keep your backup until your checkpoint loads. See the [full upgrade instructions](INSTALL.md#upgrading-to-043).

## Changes since 0.4.2

- **Flashlight shadows** now use shadow maps on Windows Direct3D 12, Direct3D 11 and Vulkan. The light reads cutouts from supported materials, so shadows follow round trash can rims, barrel lids and wire spools, and light passes through chain-link fences. Loaded objects can keep casting when they leave the camera view. Your own first-person model stays excluded. Forensic lights retain their original behavior. Unloaded objects and effects without a mesh can still lack shadows.
- Corrects translucent hands and bright sleeves on Windows Vulkan drivers that support the required exact depth-bias control. Unsupported drivers retain the previous behavior and may still show the problem.
- Supplies two missing **.44/.38 firing cues** from the player's original game data when the normal sound lookup fails in Practice, campaign or multiplayer. Existing sounds keep their normal playback. The fallback adds no items or actions to multiplayer.
- Removes the matching **Thug3 bandage** when the native game hides its head. The change is scoped to that attachment and does not change ordinary intact-head deaths.

Earlier installation, HDR, RecompLauncher, input and audio fixes remain included. The setting is named **Flashlight shadows** and defaults to **Off**. Ambient occlusion and HDR also default to **Off**. Diagnostics remain opt-in.

## Packages and first installation

- **Windows:** `Condemned2-BloodierEdition-0.4.3-Windows.zip`
- **Linux (experimental):** `Condemned2-BloodierEdition-0.4.3-Linux-experimental.tar.gz`
- **Source:** `Condemned2-BloodierEdition-0.4.3-Source.zip`

Check packages against `SHA256SUMS.txt`. A first installation requires your own supported Xbox 360 ISO or complete original extracted disc folder, including `$systemupdate`, plus the matching title update. Packages exclude playable game data, prebuilt guest-code DLL/SO files, saves, settings, diagnostic logs and captures. Presentation artwork, fonts and icons are included. See the [installation guide](INSTALL.md).

## Verification and limits

On Windows, we checked trash cans, stacked barrels, wire spools and a can completely outside the camera view in Rock Bottom on Direct3D 12, Direct3D 11 and Vulkan. Earlier tests covered flashlight shadows and the Vulkan hand and sleeve correction in Preston Hotel. These checks used one NVIDIA RTX 3090 system and selected campaign scenes.

Controlled Windows sound requests exercised both firing cues in Practice and Preston Hotel and reached the audio mixer. The native head-hide action removed the matching Practice bandage, and a fresh spawn restored its attachment. Natural firing/head-loss sequences, the originally reported visual scene, physical speaker output, other missing NPC sounds and campaign bandage behavior remain unverified.

In a local Burnback Alley match on one Windows PC, a Direct3D 12 host and a Vulkan player both cast chain-link shadows with light passing through the gaps. The host also kept casting the fence shadow with the entire section above the camera view. Each player turned the flashlight off and back on independently. The test builds used local test accounts and a private matchmaking server.

In an earlier match, two Windows Vulkan clients responded to the Flashlight shadows setting and showed opaque hands and sleeves in motion. Both missing cues reached the mixer through controlled 2D and 3D requests on each client. We did not encounter the affected bandage in the match. Public matchmaking, internet play and other multiplayer maps remain untested in these checks.

**Linux remains experimental.** The native Linux package compiled the game code and passed the same Rock Bottom can, barrel, spool and off-camera can checks under WSL2 with Mesa 23.2.1 software Vulkan. Earlier Preston Hotel tests showed a translucent hand and an overly bright sleeve with Mesa 23.2.1. We did not see this on Mesa 25.2.8. Earlier tests with different settings crashed or stalled. Hardware Vulkan, Linux multiplayer, sound and bandage fixes, physical controllers, HDR output and Steam Deck performance, audio and suspend/resume remain unverified.

The 0.4.2 updater installed both 0.4.3 packages in isolated offline tests and preserved the test saves and settings. Live release discovery and launcher restart remain unverified. See the [integration credits](INTEGRATION_CREDITS.md) and packaged license notices for acknowledgements.
