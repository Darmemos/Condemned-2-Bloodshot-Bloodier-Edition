"""Retire only complete, byte-verified Bloodshot archive caches on Windows."""
import hashlib
import json
import os
import re
import stat
from pathlib import Path
from universal_client import digest

# SHA-256 of the sorted (relative path, byte count, SHA-256) tuples for all
# 86 assets. Pinned from the old packages, independent of local metadata.
INVENTORIES = {
    'ea29ccc4f4256b098ad3aec9eb3fcd262d29e98d3571a9864854ab4acdeb4fd5',
    '03e23de29dda728cd0a272cba7b3bfd499da669971d0434a9e4336cfa6babaeb',
    '3c443a82ff59efcd3c128311ce868bf394fe0d25f439ea3c158e50e479cbd77c',
}
NAME = re.compile(r'mp-(?:[0-9a-f]{8}|[0-9a-f]{32}-[0-9a-f]{10})', re.ASCII | re.I)
ACTIVE = Path('launcher/active.json')
FLAGS = stat.FILE_ATTRIBUTE_REPARSE_POINT | stat.FILE_ATTRIBUTE_OFFLINE

def require(ok):
    if not ok:
        raise ValueError('Unrecognized or changed legacy cache')

def fingerprint(path, directory=False):
    s = path.lstat()
    require(not s.st_file_attributes & FLAGS)
    if directory:
        require(stat.S_ISDIR(s.st_mode))
    else:
        require(stat.S_ISREG(s.st_mode) and not s.st_file_attributes & stat.FILE_ATTRIBUTE_READONLY)
    return s.st_dev, s.st_ino, s.st_size, s.st_mtime_ns, s.st_nlink

def metadata(path, limit, expected=None):
    info = fingerprint(path)
    require(0 < info[2] <= limit and info[4] == 1)
    raw = path.read_bytes()
    if expected is not None:
        require(hashlib.sha256(raw).hexdigest() == expected)
    data = json.loads(raw)
    require(type(data) is dict and data.get('schema') == 1 and data.get('title_id') == '534507EF')
    return data, info

def layout(cache):
    fingerprint(cache, True)
    fingerprint(cache/'launcher', True)
    state, active_info = metadata(cache/ACTIVE, 4096)
    require(set(state) <= {'schema','title_id','game','manifest_sha256','commit_id'})
    rel = state['game']
    require(re.fullmatch(r'assets/\.installed/[0-9a-fA-F]{32}', rel))
    root = Path(rel)
    for parent in reversed((root, *root.parents)):
        fingerprint(cache/parent, True)
    manifest = root/'.setup-manifest.json'
    h = state['manifest_sha256']
    require(isinstance(h,str) and len(h)==64)
    spec, manifest_info = metadata(cache/manifest, 256*1024, h)
    require(set(spec) <= {'schema','title_id','files','prepared','temporary','iso','tu','source_kind'})
    rows = spec['files']
    require(type(rows) is list and len(rows) == 86)
    inventory = []
    for entry in rows:
        require(set(entry) == {'path','size','sha256','mtime_ns'})
        require(type(entry['path']) is str and entry['path'].isascii())
        inventory.append((entry['path'].lower(), entry['size'], entry['sha256']))
    require(hashlib.sha256(json.dumps(sorted(inventory)).encode()).hexdigest() in INVENTORIES)
    # Construct paths only after verifying the inventory against the built-in list.
    assets = {root/name:(size,sha) for name,size,sha in inventory}
    tag = root.name.lower()
    suffix = assets[root/'layer01.arch02'][1][:10]
    require(cache.name.lower() in ('mp-'+tag[:8], 'mp-'+tag+'-'+suffix))
    return assets, {manifest:manifest_info, ACTIVE:active_info}

def snapshot(cache, expected):
    # Check each directory before descending. Never follow junctions or walk
    # into additional directories, even when they are empty.
    tree = {}
    for name in expected:
        for child in (name, *name.parents):
            if child != Path('.'):
                tree.setdefault(child.parent,set()).add(child)
    result = {}
    for parent in sorted(tree, key=lambda p:len(p.parts)):
        result[parent] = fingerprint(cache/parent, True)
        require({parent/p.name for p in (cache/parent).iterdir()} == tree[parent])
    for name in expected:
        result[name] = fingerprint(cache/name)
    return result, sorted(tree, key=lambda p:-len(p.parts))

def retire(cache):
    assets, meta = layout(cache)
    files = [*assets, *meta]
    before, dirs = snapshot(cache, files)
    require(all(before[p]==v for p,v in meta.items()))
    require(all(before[p][2]==size for p,(size,_) in assets.items()))
    print('Checking previous multiplayer files. This may take a minute...', flush=True)
    for name, (_, expected) in assets.items():
        require(digest(cache/name)==expected)
    require(snapshot(cache, files)[0] == before)
    # Remove exact names only. Unlinking a shared video leaves the original
    # NTFS link intact. Never clear attributes or recursively remove a tree.
    for name in files:
        for parent in reversed(name.parents):
            require(fingerprint(cache/parent, True)[:2]==before[parent][:2])
        require(fingerprint(cache/name)==before[name])
        (cache/name).unlink()
    for name in dirs:
        require(fingerprint(cache/name, True)[:2]==before[name][:2])
        (cache/name).rmdir()

def cleanup(data):
    try:
        require(os.name=='nt' and data.name.lower()=='data' and data.parent.name.lower()=='multiplayer')
        require(data.is_absolute() and data.resolve(strict=True)==data)
        fingerprint(data.parent, True)
        fingerprint(data, True)
        candidates = [p for p in data.iterdir() if NAME.fullmatch(p.name)]
        for cache in candidates:
            try:
                retire(cache)
                print('Removed a verified old multiplayer cache.', flush=True)
            except (OSError, ValueError, KeyError, TypeError, RecursionError, OverflowError):
                print('Skipped or stopped old cache cleanup. Multiplayer can continue.', flush=True)
    except (OSError, ValueError, RuntimeError):
        print('Old cache cleanup unavailable. Multiplayer can continue.', flush=True)
