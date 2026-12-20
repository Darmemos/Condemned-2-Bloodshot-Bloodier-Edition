"""Player-side patching and verification. Build an alternate EXE from the user's own 0.4.4 installation."""
import bz2
import hashlib
import json
import os
from pathlib import Path
import shutil
import tempfile,struct
import subprocess
import sys

def number(buf):
    raw = int.from_bytes(buf, "little")
    return -(raw & ((1<<63)-1)) if raw >> 63 else raw


def apply_delta(old, patch):
    if patch[:8] != b"BSDIFF40":
        raise ValueError("Invalid multiplayer update")
    a, b, size = (number(patch[i:i+8]) for i in (8, 16, 24))
    if not (0 < size <= 64<<20 and 0 < a and 0 < b and 32+a+b <= len(patch)):
        raise ValueError("Invalid update size")
    controls = bz2.decompress(patch[32:32+a])
    diff = bz2.decompress(patch[32+a:32+a+b])
    extra = bz2.decompress(patch[32+a+b:])
    out = bytearray()
    pos = d = e = 0
    for i in range(0,len(controls),24):
        x, y, seek = (number(controls[j:j+8]) for j in (i,i+8,i+16))
        if min(x,y)<0 or len(out)+x+y>size or d+x>len(diff) or e+y>len(extra):
            raise ValueError("Damaged update")
        block = bytearray(diff[d:d+x])
        for j in range(max(0,-pos),min(x,len(old)-pos)):
            if old[pos+j]:
                block[j] = (block[j]+old[pos+j]) & 255
        out.extend(block)
        out.extend(extra[e:e+y])
        d += x
        e += y
        pos += x+seek
    if len(out) != size:
        raise ValueError("Incomplete update")
    return out


def checksum(data):
    return hashlib.sha256(data).hexdigest()


XEX='d10110a201469d5d1fe75cb71bcaedd497544f26'

def digest(path):
    value=hashlib.sha256()
    with path.open('rb') as f:
        for chunk in iter(lambda:f.read(4<<20),b''):value.update(chunk)
    return value.hexdigest()

def safe_dir(path):
    if path.is_symlink() or getattr(path,'is_junction',lambda:False)():
        raise ValueError('Please use a regular folder for multiplayer data.')
    path.mkdir(exist_ok=True)
    return path

def replace(path,data):
    with tempfile.NamedTemporaryFile(dir=path.parent,delete=False) as f:
        tmp=Path(f.name)
        try:f.write(data)
        except BaseException:
            f.close()
            tmp.unlink(missing_ok=True)
            raise
    try:tmp.replace(path)
    finally:tmp.unlink(missing_ok=True)

def sync(path,data):
    if not path.is_file() or path.read_bytes()!=data:replace(path,data)

def update(original,target,patch,versions):
    before,after=versions
    if checksum(original)!=before:
        raise ValueError('Wrong base game for '+target.name+'. Use the prepared US 0.4.4 release.')
    if not target.is_file() or digest(target)!=after:
        data=apply_delta(original,patch.read_bytes())
        if checksum(data)!=after:
            raise ValueError('Multiplayer patch verification failed. Extract the full ZIP again.')
        replace(target,data)

def canonical_dll(data,expected,stamp):
    if checksum(data)==expected:return data
    # The timestamp varies across otherwise identical installs. Accept no other changes.
    pe=int.from_bytes(data[60:64],"little")
    if len(data)>=64 and 64<=pe<=len(data)-12 and data[:2]==b'MZ' and data[pe:pe+4]==b'PE\0\0':
        rebuilt=data[:pe+8]+bytes.fromhex(stamp)+data[pe+12:]
        if checksum(rebuilt)==expected:return rebuilt
    raise ValueError(f'Unsupported game DLL ({len(data)} bytes, {checksum(data)[:16]}). Prepare the original US Windows 0.4.4 game first. Replacing Multiplayer alone will not repair the base game.')

def shader_ok(path):
    if not path.is_file():return False
    with path.open('rb') as f:h=f.read(32)
    return len(h)==32 and h[:8]==b'DXIL\x02\0\0\0' and 0<int.from_bytes(h[24:28],'little')<=path.stat().st_size-32

def resources(game,runtime,windows):
    safe_dir(runtime/'cache')
    shaders=Path('cache/shaders.bin')
    if not shader_ok(game/shaders):
        raise ValueError('Base shader cache is incomplete. Finish the original Bloodier Edition setup first.')
    # Windows appends compiled records. Seed once per upgrade and keep later additions.
    stamp=runtime/'cache'/'mp-shader-base.txt'
    version=b'0.4.4'
    if not shader_ok(runtime/shaders) or not stamp.is_file() or stamp.read_bytes()!=version:
        replace(runtime/shaders,(game/shaders).read_bytes())
        replace(stamp,version)
    if not (runtime/'settings.toml').exists() and (game/'settings.toml').is_file():
        replace(runtime/'settings.toml',(game/'settings.toml').read_bytes())
    if not windows and (game/'fonts').is_dir():
        safe_dir(runtime/'fonts')
        for f in (game/'fonts').glob('*.ttf'):sync(runtime/'fonts'/f.name,f.read_bytes())

def stage(folder):
    if sys.platform.startswith('linux'):
        from linux_runtime import stage_linux
        return stage_linux(folder)
    game=folder.parent.parent/'game'
    spec=json.loads((folder/'compat.json').read_bytes())
    for name in ['Condemned2.exe','Condemned2.dll',*spec['files']]:
        if not (game/name).is_file():
            raise ValueError('Missing game/'+name+'. Extract the complete Windows 0.4.4 package and finish setup before installing multiplayer.')
    exe=(game/'Condemned2.exe').read_bytes()
    versions=json.loads((folder/'versions.json').read_bytes())
    before,after,delta_hash=json.loads((folder/'penalty.json').read_bytes())
    if checksum(exe)!=versions[0]:
        raise ValueError('Unexpected game/Condemned2.exe. This build supports Windows 0.4.4 US only.')
    original=canonical_dll((game/'Condemned2.dll').read_bytes(),before,spec['timestamp'])
    if digest(folder/'parry.bsdiff')!=delta_hash:raise ValueError('Damaged kick patch. Re-extract the complete ZIP.')
    runtime=safe_dir(folder/'runtime')
    update(exe,runtime/'Condemned2.exe',folder/'update.bsdiff',versions)
    update(original,runtime/'Condemned2.dll',folder/'parry.bsdiff',(before,after))
    # A verified stamp avoids filesystem timestamp rounding, clock changes and cloud restore dates.
    stamp=runtime
    for part in ('compiler','work','Condemned2'):stamp=safe_dir(stamp/part)
    key=hashlib.sha1((runtime/'Condemned2.exe').read_bytes()).hexdigest()
    sync(stamp/'built.txt',f'{key} {XEX} x86-64-v2\n'.encode())
    safe_dir(runtime/'fonts')
    for name,expected in spec['files'].items():
        target=runtime/name
        if not target.is_file() or digest(target)!=expected:
            data=(game/name).read_bytes()
            if checksum(data)!=expected:
                raise ValueError('Base file game/'+name+' does not match 0.4.4. Restore it from the original release.')
            replace(target,data)
    resources(game,runtime,True)
    return runtime
