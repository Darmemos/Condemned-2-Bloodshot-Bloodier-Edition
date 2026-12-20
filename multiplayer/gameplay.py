"""Build only the modified units in a separate directory. Never write to the installation."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess as sp
from concurrent.futures import ThreadPoolExecutor

here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("game", type=Path, help="Prepared 0.4.4 Windows folder")
parser.add_argument("output", type=Path, help="New, empty build directory")
args = parser.parse_args()
game = args.game.resolve()
dest = args.output.resolve()
if dest.is_relative_to(game) or dest.exists() or not __debug__:
    raise SystemExit("Choose a new directory outside the game and run without -O")
cc = game / "game/compiler"
gen = cc / "work/Condemned2"
edits = here / "edits"
mods = {int(k): v for k, v in json.loads((edits / "units.json").read_bytes()).items()}

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def merge(i):
    # Each @@ line gives the original zero-based line index and number of
    # lines to replace. The replacement ends at the next @@ or end of file.
    name = f"ppc_recomp.{i}.cpp"
    source = (gen / name).read_bytes().replace(b"\r\n", b"\n")
    before, after = mods[i]
    if hashlib.sha256(source).hexdigest() != before:
        raise ValueError(f"Unsupported generated unit {name}")
    lines = source.splitlines(True)
    result = []
    cursor = 0
    for line in (edits / f"ppc_recomp.{i}.edit").read_text().splitlines(True):
        if line.startswith("@@ "):
            start, count = map(int, line[3:].split())
            if start < cursor or count < 0 or start + count > len(lines):
                raise ValueError(f"Invalid edit in {name}")
            result.extend(lines[cursor:start])
            cursor = start + count
        else:
            result.append(line.encode())
    updated = b"".join(result + lines[cursor:])
    if hashlib.sha256(updated).hexdigest() != after:
        raise ValueError(f"Unexpected result in {name}")
    (dest / name).write_bytes(updated)

def compile_unit(i):
    f=dest/f'ppc_recomp.{i}.cpp'
    args='-target x86_64-pc-windows-msvc -fms-compatibility-version=19.40 -std=c++20 -O2 -march=x86-64-v2 -ffp-contract=off -fno-math-errno -mno-stack-arg-probe -fno-strict-aliasing -DNDEBUG -DPPC_GAME_CODE -nostdinc -nostdinc++ -w -mllvm -inline-threshold=500'.split()
    sp.run([cc/'clang.exe',*args,'-isystem',cc/'include/freestanding','-I',cc/'include','-I',gen,'-c',f,'-o',f.with_suffix('.obj')],cwd=dest,check=True)
    print(i,'compiled')
def link():
    name='prepared.dll'
    folder=dest
    folder.mkdir(exist_ok=True)
    libs=[sorted((Path(os.environ['ProgramFiles(x86)'])/'Windows Kits/10/Lib').glob('*/um/x64/kernel32.lib'))[-1]]
    objects=[(dest if i in mods else gen)/f'ppc_recomp.{i}.obj' for i in range(64)]
    sp.run([cc/'lld-link.exe','/dll','/noentry','/nodefaultlib','/machine:x64','/opt:noicf','/timestamp:0','/def:'+str(gen/'exports.def'),'/implib:code.lib','/out:'+name,cc/'Condemned2.lib',gen/'ppc_func_mapping.obj',*objects,*libs],cwd=folder,check=True)
    print(name,sha(folder/name))
if __name__=='__main__':
    dest.mkdir(exist_ok=True)
    assert (gen/'built.txt').read_text().split()==[hashlib.sha1((game/'game/Condemned2.exe').read_bytes()).hexdigest(),'d10110a201469d5d1fe75cb71bcaedd497544f26','x86-64-v2']
    for i in mods:merge(i)
    with ThreadPoolExecutor(4) as pool:list(pool.map(compile_unit,mods))
    link()
