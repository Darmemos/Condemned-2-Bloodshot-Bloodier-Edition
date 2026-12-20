from pathlib import Path
import os,struct,json,hashlib,shutil,re,zlib,tempfile
def sha(b):return hashlib.sha256(b).hexdigest()
from universal_client import digest as filehash,safe_dir,sync,XEX
def check(ok,msg):
    if not ok:raise ValueError(msg)
def extended(path):
    path=str(path.absolute())
    prefix=chr(92)*2+'?'+chr(92)
    if path.startswith(prefix):return Path(path)
    if path.startswith(chr(92)*2):return Path(prefix+'UNC'+chr(92)+path[2:])
    return Path(prefix+path)

def prepared(root):
    state=next((root/k/'active.json' for k in ('launcher','.launcher') if (root/k/'active.json').is_file()),None)
    check(state,'Finish preparing Bloodier Edition 0.4.4 before installing multiplayer.')
    active=json.loads(state.read_bytes())
    rel=active.get('game','')
    check(active.get('schema')==1 and active.get('title_id')=='534507EF' and
          re.fullmatch('assets/.installed/[0-9a-fA-F]{32}',rel),'Unsupported game layout. Use the prepared US 0.4.4 release.')
    src=root/rel
    if os.name=='nt':src=extended(src)
    raw=(src/'.setup-manifest.json').read_bytes()
    check(sha(raw)==active.get('manifest_sha256'),'Base game setup manifest mismatch. Repair the original game first.')
    manifest=json.loads(raw)
    files=manifest['files']
    seen=set()
    for item in files:
        name=item['path']
        check(name and not any(c in name for c in '\\:\x00') and not set(name.split('/')).intersection({'','.','..'}) and
              name.casefold() not in seen,'Invalid asset path.')
        seen.add(name.casefold())
        a=src/name
        check(a.is_file() and a.stat().st_size==item['size'],'Missing or incomplete game asset '+a.name+'. Finish base game setup and keep the game locally available.')
    check({'layer01.arch02','layer02.arch02','default.xex'}<=seen,'Incomplete game setup.')
    return active,manifest

def prepare(folder):
    root=folder.parent.parent
    active,manifest=prepared(root)
    src=extended(root/active['game'])
    dest=safe_dir(folder/'ranges')
    for n,part in enumerate(('moves','hands'),1):
        spec=json.loads((folder/(part+'.json')).read_bytes())
        archive=src/f'Layer0{n}.Arch02'
        check(filehash(archive)==spec['source'],'Unsupported base data. Check the US 0.4.4 installation.')
        ranges=zlib.decompress((folder/(part+'.patch')).read_bytes())
        check(sha(ranges)==spec['patch'],'Damaged multiplayer asset update. Extract the complete ZIP again.')
        target=dest/(part+'.ranges')
        check(not target.is_symlink(),'Unexpected link in multiplayer data.')
        sync(target,ranges)
    check(hashlib.sha1((src/'default.xex').read_bytes()).hexdigest()==XEX,'Use the supported US 0.4.4 title update.')
    return root
