# Version 0.4.4

## Changes since 0.4.3

**Rock Bottom** fixes a moment when the hooded attacker popped into view after the alley fight. He now comes into view as the camera turns. We verified the scene on Windows with DirectX 12 at both 100% and 120% FOV.

**Rendering performance** improves as Ethan gets up in the alley. The DirectX 12 renderer skips redundant buffer clears while keeping the original lighting and shadows. The frame rate can still dip as more of the alley comes into view.

**Flashlight shadows** take less work to render on DirectX 12, DirectX 11 and Vulkan. Solid objects skip unnecessary color shading. Shadow resolution and filtering stay the same, and transparent surfaces like chain-link fences still cast their cutout patterns.

**Detective Mode** keeps mouse look active while evidence choices are on screen. Hold the right mouse button to examine a clue, move the mouse to look around, and use W and S to highlight answers. Press E to select one. These are the default bindings. Phone, notebook and dialogue choices keep their existing controls.

**Campaign cheats** are available under **Pause → Options → Cheats** during a single-player mission. The menu stays hidden in the main menu, Fight Club, Practice and multiplayer.

- Toggle **God mode**, **Infinite ammo** or **Ghost mode**. Ghost mode hides you from sight, but enemies can still hear you. God mode does not prevent scripted mission failures.
- Queue **Refill health**, **Refill ammo** or **Refill armor** for the next time you resume. Missions without native armor capacity use a temporary 100-point shield.
- **Give all weapons**, **Give all gear** and **Give all mods** grant compatible items on resume. Select a queued action again to cancel it.

The switches reset when a level loads or the player character changes. **Back up your save before using cheats.** Health, ammunition and inventory changes can carry over in normal saves.

**Save handling** now prepares replacement metadata before replacing a save slot. If replacement fails, the game tries to restore the previous slot.

**Diagnostics** remain off by default. This update removes a tutorial graphics probe and redundant checks that ran while inspecting save availability. The launcher still offers a diagnostic run for troubleshooting.

## Installation and updates

Download the archive for your platform and verify it against `SHA256SUMS.txt`.

- Windows players need `Condemned2-BloodierEdition-0.4.4-Windows.zip`.
- Linux players need `Condemned2-BloodierEdition-0.4.4-Linux-experimental.tar.gz`.
- Developers can use `Condemned2-BloodierEdition-0.4.4-Source.zip`.

The packages contain no playable game data. A first installation requires your own supported Xbox 360 ISO or complete original extracted disc folder, including `$systemupdate`, and the matching title update.

Launchers from 0.4.2 onward can offer compatible updates after publication. For a local build or an installation on 0.4.1, follow the [manual upgrade guide](INSTALL.md#upgrading-to-044). Close the game and launcher first. Back up saves and settings, merge the new package into the existing folder, and choose **Prepare game**. Keep your installed game data and launcher state in place.

## Testing limits

We tested mouse look with two evidence lists in Preston Hotel on Linux under WSL using software Vulkan. Doll Factory and live Windows testing of this fix remain open. Windows gameplay testing covered God mode, health and ammo refills in Rock Bottom and checked campaign exclusion in a private multiplayer match. Automated tests cover all nine actions. The other six actions still need live gameplay checks. Native Linux remains experimental.
