"""Atomic writes for local multiplayer status and endpoint files."""
from pathlib import Path
import tempfile

from setup_backend import no_links


def replace(path, content):
    no_links(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        tmp = Path(stream.name)
        try:
            stream.write(content)
            stream.close()
            tmp.replace(path)
        finally:
            tmp.unlink(missing_ok=True)
