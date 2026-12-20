# MP v1.0.0 for Windows x64

Use a prepared US Bloodier Edition 0.4.4 installation. See [player instructions](Multiplayer/README.txt) for setup, sign-in, relay privacy and optional diagnostics.

## Build the add-on

Build the native Windows release target with the existing project toolchain. Keep the original 0.4.4 install separate. Use Python 3.13 with bsdiff4 1.4.4 and the Windows SDK. From the source root, replace the two example paths below.

~~~powershell
$game = "C:\Games\BloodierEdition"
$resources = "C:\Downloads\mp-v1.0.0.zip"
python -B multiplayer/gameplay.py $game out/mp-guest
python -B multiplayer/package.py $game out/build/release/Condemned2.exe out/mp-guest/prepared.dll $resources out/mp-v1.0.0.zip
~~~

Choose a new output directory and ZIP for each build. The gameplay step verifies nine generated units, applies the edits to copies and links against the other prepared objects. The packager takes only the Python runtime, notices and two asset overlays listed in resources.json from the separately supplied MP v1.0.0 or mp043netfix archive. It checks each hash and regenerates both binary updates from the local build. Game data, overlay binaries and accounts stay outside Git.

## Integration

Play Multiplayer.cmd starts the adapter, which binds to loopback and launches a separate runtime. The Guide authenticates with RexLiveless over HTTPS. The community relay handles discovery and match traffic. It sees display names and IP addresses and does not verify name ownership. Keep the relay address and certificate pin in bridge.py together when rotating endpoints. Combat recording defaults to off.

Run CTest from the Windows build directory. Verify the menu version, create and join a Player Match, start gameplay, then leave and rejoin. Confirm that campaign saves and settings stay unchanged after a fresh install and an upgrade.
