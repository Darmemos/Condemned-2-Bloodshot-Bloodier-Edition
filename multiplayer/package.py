"""Build the standalone Windows multiplayer add-on. Use only a locally prepared game."""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile

import bsdiff4

HERE = Path(__file__).resolve().parent
DATA = "Multiplayer/Data/"
CLIENT = ("adapter.py", "bridge.py", "combat_sessions.py", "guest_protocol.py",
          "hands.py", "legacy_cache.py", "play.py", "universal_client.py",
          "compat.json", "hands.json", "moves.json")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def build(base, host, gameplay, resources, output):
    # Import only the approved runtime, notices and two versioned overlays.
    items = {}
    with zipfile.ZipFile(resources) as archive:
        for name, expected in json.loads((HERE / "resources.json").read_bytes()).items():
            data = archive.read(name)
            if digest(data) != expected:
                raise ValueError(f"Unexpected resource {name}")
            items[name] = data
    for name in CLIENT:
        data = (HERE / DATA / name).read_bytes().replace(b"\r\n", b"\n")
        if name.endswith(".py"):
            compile(data, name, "exec")
        items[DATA + name] = data
    for name in ("Multiplayer/Play Multiplayer.cmd", "Multiplayer/README.txt", "CHANGELOG.txt"):
        items[name] = (HERE / name).read_text().replace("\n", "\r\n").encode()

    base = base / "game"
    for name, expected in json.loads(items[DATA + "compat.json"])["files"].items():
        if digest((base / name).read_bytes()) != expected:
            raise ValueError(f"Unexpected base file {name}")

    exe = (base / "Condemned2.exe").read_bytes()
    dll = bytearray((base / "Condemned2.dll").read_bytes())
    timestamp = int.from_bytes(dll[60:64], "little") + 8
    dll[timestamp:timestamp+4] = bytes(4)
    if (digest(exe) != "cf5dd2e12c991374dc6c4280ff9e9f51d6fab0d8ce7db597108e5010f0012142" or
            digest(dll) != "2ba01b1396f6122565fc020a8d1b08f3031205e8a226805fa004042b90b34b66"):
        raise ValueError("Expected the US 0.4.4 Windows release")
    runtime, guest = host.read_bytes(), gameplay.read_bytes()
    if b"MP v1.0.0" not in runtime or any(marker in runtime + guest for marker in
                                             (b"QA_LOCAL_NAME", b"lab.pad", b"lab.fps", b"guard.bin")):
        raise ValueError("Expected a release build")
    for name, original, updated in (("update", exe, runtime), ("parry", bytes(dll), guest)):
        patch = bsdiff4.diff(original, updated)
        if bsdiff4.patch(original, patch) != updated:
            raise ValueError(f"Failed to reconstruct {name}")
        items[DATA + name + ".bsdiff"] = patch
    items[DATA + "versions.json"] = json.dumps([digest(exe), digest(runtime)]).encode()
    items[DATA + "penalty.json"] = json.dumps([
        digest(dll), digest(guest), digest(items[DATA + "parry.bsdiff"])
    ]).encode()
    items[DATA + "checksums.txt"] = "".join(
        f"{digest(items[name])}  {name.removeprefix('Multiplayer/')}\n"
        for name in sorted(items) if name.startswith(DATA)
    ).encode()
    with zipfile.ZipFile(output, "x") as archive:
        for name, data in sorted(items.items()):
            archive.writestr(zipfile.ZipInfo(name, (2026, 12, 20, 0, 0, 0)), data,
                             compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    with zipfile.ZipFile(output) as archive:
        if archive.testzip() or any(archive.read(n) != b for n, b in items.items()):
            raise ValueError("ZIP verification failed")
    print(output.name, digest(output.read_bytes()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("base", "host", "gameplay", "resources", "output"):
        parser.add_argument(arg, type=Path)
    build(**vars(parser.parse_args()))
