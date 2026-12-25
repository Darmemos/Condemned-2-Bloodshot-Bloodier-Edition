# Bloodier Edition 0.4.8

## Graphics and audio

- Reduced the checkerboard pattern around bright lights at higher render resolutions while preserving the original bloom intensity and exposure. This addresses [issue #21](https://github.com/linkssy2/Condemned-2-Bloodshot-Bloodier-Edition/issues/21) in campaign and multiplayer.
- Direct3D 12 starts with 48 MiB of vertex and index upload buffers across three frames, down from 288 MiB. Buffers grow on demand. Native Linux uses the same code through vkd3d.
- With asynchronous shader compilation enabled, a dedicated worker can build Direct3D 12 graphics pipelines while other workers compile shaders. Shaders requested by recent draws move ahead in the queue.
- Reduced loud combat spikes when several impacts play at once. The mixer now checks the selected speaker layout and reduces peaks across channels together to preserve directional sound. This addresses the overload observed while investigating [issue #14](https://github.com/linkssy2/Condemned-2-Bloodshot-Bloodier-Edition/issues/14).
- The mixer adds buffering when playback runs dry and can release unused buffers after two minutes of stable playback. This runs automatically on Windows and Linux.

Thanks to the players who reported the bloom and combat audio issues.

The performance changes adapt TGP482's [upload buffers](https://github.com/TGP482/Xbox360XEXRecomp/commit/d5774c791cbf85a145bd5ddb15c3ea56da28417c), [pipeline scheduling](https://github.com/TGP482/Xbox360XEXRecomp/commit/8e5bbacf296328ea5ba8408d4f9a7c8213591412), [draw order](https://github.com/TGP482/Xbox360XEXRecomp/commit/fc98b1c5e39970aa5ecb278beee2abe9419dcf33) and [audio buffering](https://github.com/TGP482/Xbox360XEXRecomp/commit/08a6d7e930fb89547ccc9cd8c34be86994424a55) from Xbox360XEXRecomp.

## Updating from 0.4.7

Back up your saves and settings, then close the game. Once the patch is published, use **Check for updates → Install update** in the launcher. For a local package, follow the [same-folder upgrade instructions](https://github.com/linkssy2/Condemned-2-Bloodshot-Bloodier-Edition/blob/v0.4.8/docs/INSTALL.md#upgrading-to-048).

## Downloads

| Package | Use |
| --- | --- |
| Condemned2-BloodierEdition-0.4.8-Windows.zip | Windows x64 |
| Condemned2-BloodierEdition-0.4.8-Linux-experimental.tar.gz | Experimental native Linux x86-64 with Vulkan |
| Condemned2-BloodierEdition-0.4.8-Source.zip | Source and build instructions |

Use **SHA256SUMS.txt** to verify your download. For a fresh installation, extract the full package to a writable folder. Supply your own supported Xbox 360 disc image or complete extracted disc folder and matching title update, then choose **Prepare game** and **Play**.

## Looking for a match?

Join the [Condemned community Discord](https://discord.gg/ygswhWuTu) to find other players and arrange online matches.
