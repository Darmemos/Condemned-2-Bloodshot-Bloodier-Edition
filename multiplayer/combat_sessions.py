"""Local recording preferences and rotation for the single Windows launcher."""
import re
import secrets
import stat
from pathlib import Path

STREAMS = {'game.bin': 250000, 'net.bin': 1000000, 'pad.bin': 1000000}
LIMIT = 5

def regular(path, directory=False):
    info = path.lstat()
    if (getattr(info, 'st_file_attributes', 0) & 0x1400 or
            not (stat.S_ISDIR(info.st_mode) if directory else
                 stat.S_ISREG(info.st_mode) and info.st_nlink == 1)):
        raise ValueError('Unrecognized file or folder')
    return info


def preference(root):
    path = root / 'Diagnostics.txt'
    try:
        if regular(path).st_size > 1024:
            return False
        return path.read_text(encoding='utf-8-sig').strip().lower() == 'on'
    except FileNotFoundError:
        return False


def managed(folder):
    # Older manual recordings and renamed or annotated folders are never rotated.
    if not re.fullmatch(r'integrated-[0-9a-f]{16}', folder.name):
        return None
    try:
        created = regular(folder, True).st_mtime_ns
        files = list(folder.iterdir())
        for item in files:
            if item.name not in STREAMS:
                return None
            size = regular(item).st_size
            if size % 24 or size > STREAMS[item.name] * 24:
                return None
        return created
    except (ValueError, OSError):
        return None


def configure(root, env):
    for name in STREAMS:
        env.pop('C2_COMBAT_' + Path(name).stem.upper(), None)
    try:
        regular(root, True)
        if preference(root):
            parent = root / 'CombatLogs'
            parent.mkdir(exist_ok=True)
            regular(parent, True)
            session = parent / ('integrated-' + secrets.token_hex(8))
            if len(str(session)) > 480:
                raise ValueError('Long path')
            old = sorted((stamp, path) for path in parent.iterdir()
                         if (stamp := managed(path)) is not None)
            session.mkdir()
            for stamp, path in old[:max(0, len(old) + 1 - LIMIT)]:
                regular(parent, True)
                if managed(path) != stamp:
                    raise ValueError('Changed log folder')
                for name in STREAMS:
                    (path / name).unlink(missing_ok=True)
                path.rmdir()
            env.update({'C2_COMBAT_' + Path(n).stem.upper(): str(session / n) for n in STREAMS})
            return True
    except (ValueError, OSError, EOFError):
        return False
