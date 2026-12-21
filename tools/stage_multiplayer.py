"""Stage the unified Windows game in an isolated build tree."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

from package_source import ROOT, safe_file, source_names

OUTPUT = ROOT / "out/build/multiplayer"


def stage():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUTPUT) as temp:
        tree = Path(temp)
        for name in source_names(ROOT):
            if name.startswith(("multiplayer/", "docs/", "launcher/", "linux/")):
                continue
            src = safe_file(ROOT, name)
            dest = tree / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            raw = src.read_bytes()
            if src.suffix in {".cpp", ".h", ".py", ".txt"}:
                raw = raw.replace(b"\r\n", b"\n")
            dest.write_bytes(raw)
        # Do not let Git resolve patch paths relative to a parent source checkout.
        subprocess.run(["git", "apply", "--no-index", "--whitespace=nowarn",
                        str(ROOT / "multiplayer/native.patch")], cwd=tree, check=True,
                       env=dict(os.environ, GIT_CEILING_DIRECTORIES=str(OUTPUT)))
        if not (tree / "resources/multiplayer.manifest").is_file():
            raise RuntimeError("The multiplayer variant was not applied.")
        (tree / "assets").mkdir()
        shutil.copyfile(ROOT / "assets/default.xex", tree / "assets/default.xex")
        for src in tree.rglob("*"):
            if src.is_file():
                dest = OUTPUT / "source" / src.relative_to(tree)
                dest.parent.mkdir(parents=True, exist_ok=True)
                if not dest.is_file() or dest.read_bytes() != src.read_bytes():
                    shutil.copyfile(src, dest)


if __name__ == "__main__":
    stage()
