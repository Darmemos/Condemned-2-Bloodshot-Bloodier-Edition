"""Launch the verified private runtime. Never modify campaign files or store a password."""
import asyncio, ctypes, json, os, re, subprocess, sys
from pathlib import Path
import bridge, secrets, shutil, tempfile
from universal_client import stage, safe_dir, replace
from hands import prepare

HOME=Path(__file__).resolve().parent
WINDOWS=os.name=='nt'

def guide_key(path):
    if not path.exists():
        path.write_text('Home\n# Home, End, Insert, PageUp, PageDown, F10 or Ctrl+Shift+G. Restart after editing.\n',encoding='utf-8')
    key=path.read_text(encoding='utf-8-sig').split('#',1)[0].strip() or 'Home'
    if not re.fullmatch(r'Home|End|Insert|PageUp|PageDown|F10|Ctrl\+Shift\+[A-Z]',key,re.I):
        raise ValueError('Check GuideKey.txt. Try Home, End, Insert, PageUp, PageDown, F10 or Ctrl+Shift+G.')
    return key

def environment(cache,guide,own=None):
    env=os.environ
    if not WINDOWS:
        from linux_runtime import game_env
        env=game_env(guide.parents[2])
    env={k:v for k,v in env.items() if not k.upper().startswith(('C2_','BLOODSHOT_','XEX_','REXLIVELESS_','REXGLUE_','PYTHON'))}
    env.update(BLOODSHOT_GUIDE_KEY=guide_key(guide.parent.parent/'GuideKey.txt'),C2_LAN_PICKER='1',C2_PRIVATE_HUB='0',C2_LAN_CLOCK='1',
               REXGLUE_GUIDE_DATA=str(guide),REXLIVELESS_MOCK='0',REXLIVELESS_FORCE_RELAY='0',BLOODSHOT_BASE_GAME=str(cache))
    if own is not None:env['BLOODSHOT_GAME_BASE']=str(own)
    return env

def notify(text):
    if WINDOWS:
        ctypes.windll.user32.MessageBoxW(0,text,'Condemned 2 multiplayer',0x10040)
    else:
        print(text,file=sys.stderr,flush=True)
        if shutil.which('zenity') and (os.getenv('DISPLAY') or os.getenv('WAYLAND_DISPLAY')):
            from linux_runtime import game_env
            env=game_env(HOME.parents[1])
            env.pop('LD_LIBRARY_PATH',None)
            subprocess.run(['zenity','--error','--no-markup','--text',text],env=env)

def seed_campaign(folder,runtime):
    target=runtime/'hdd'
    source=folder.parent.parent/('game/hdd' if WINDOWS else 'hdd')
    if target.is_symlink() or getattr(target,'is_junction',lambda:False)():
        raise ValueError('Use a separate multiplayer save folder.')
    if target.exists() or not source.is_dir():return
    with tempfile.TemporaryDirectory(dir=runtime) as tmp:
        dest=Path(tmp)/'hdd'
        def skip(parent,names):
            return [n for n in names if n.lower() in ('rexliveless','account.json') or
                    (Path(parent)/n).is_symlink() or getattr(Path(parent)/n,'is_junction',lambda:False)()]
        shutil.copytree(source,dest,ignore=skip)
        dest.rename(target)

def status(folder,text):
    replace(folder/'connection.txt',(text+'\n').encode())

def failure(code,runtime):
    tip='Check game setup and driver support. The original game is unchanged.'
    if (runtime/'graphics-failure.txt').exists():
        tip='Graphics initialization failed. Check DirectX 12 support and your graphics driver.'
    elif not WINDOWS:
        tip={-4:'Unsupported CPU instruction. Check x86-64-v2 support.',-9:'Game was stopped. Check available memory.',
             -11:'The native game crashed. Check the Vulkan driver and game log.',1:'Check Vulkan support, the native libraries and game setup.'}.get(code,tip)
    else:
        tip={
            0xc000001d:'CPU instruction unavailable. This build targets x86-64-v2. Check CPU features and the faulting module.',
            0xc0000005:'Game access violation. Check the faulting module in Windows Event Viewer.',
            0xc0000135:'A required library is missing. Restore the complete 64-bit 0.4.4 installation.',
            0xc000007b:'Invalid or wrong-architecture library. Restore the original 64-bit game libraries.',
            0xc0000139:'A library entry point is missing. Check the 0.4.4 version and DLLs.',
            0xc0000017:'Insufficient memory. Close other programs and try again.',
            0xc0000142:'A library failed to initialize. Check the failing module and the original installation.',
            0x887a0005:'Graphics device removed. Check the GPU driver.',
            0x887a0006:'Graphics device stopped responding. Check the GPU driver.'
        }.get(code & 0xffffffff,tip)
    detail=f'0x{code & 0xffffffff:08X}' if WINDOWS else str(code)
    return f'Game exited ({detail}). '+tip

def message(exc):
    if isinstance(exc,PermissionError):return 'Access denied. Close the game and use a writable, fully downloaded folder. On Linux check execution permissions.'
    if isinstance(exc,FileNotFoundError):return 'Missing '+Path(exc.filename or 'file').name+'. Check the original setup and extract the entire multiplayer ZIP.'
    if isinstance(exc,OSError):
        if exc.errno==28 or getattr(exc,'winerror',None)==112:return 'Drive full. Make space for the multiplayer cache and launch again.'
        if getattr(exc,'winerror',None)==206:return 'Install path too long. Move the whole game to a shorter path.'
        if getattr(exc,'winerror',None) in (362,426,4350,1920):return 'Game files unavailable. Fully download the game from cloud storage first.'
        return 'File or startup error '+str(getattr(exc,'winerror',None) or exc.errno)+'. Check the installation and available space.'
    if isinstance(exc,(KeyError,TypeError,json.JSONDecodeError,UnicodeError)):return 'Incomplete setup metadata. Repair the base installation and extract the complete multiplayer ZIP.'
    if isinstance(exc,subprocess.CalledProcessError):return 'Native game library could not load. Verify the Linux base game and CPU compatibility.'
    if isinstance(exc,ValueError):return str(exc)
    return 'Could not start multiplayer ('+type(exc).__name__+'). Check the original installation.'

async def run(mode,folder=HOME):
    if mode not in ('direct','prepare'):raise ValueError('Open the regular game launcher.')
    status(folder,'Preparing multiplayer files')
    if not WINDOWS:raise ValueError("Windows only")
    from universal_client import digest
    rows=(folder/'checksums.txt').read_text().splitlines()
    if len(rows)<10:raise ValueError("Incomplete multiplayer install.")
    for line in rows:
        expected,name=line.split('  ',1)
        if not name.startswith('Data/') or '..' in name or not (folder.parent/name).is_file() or digest(folder.parent/name)!=expected:
            raise ValueError('Missing or damaged multiplayer file '+Path(name).name+'. Extract the full ZIP.')
    runtime=stage(folder)
    status(folder,'Checking game assets')
    cache=prepare(folder)
    seed_campaign(folder,runtime)
    guide=safe_dir(folder/'rex-profile')
    guide_key(folder.parent/'GuideKey.txt')
    # Only after package, runtime, originals, overlays and profile setup pass.
    if Path(__file__).absolute().parent == folder:
        from legacy_cache import cleanup
        cleanup(folder)
    from combat_sessions import retire_shortcut, configure
    retire_shortcut(folder.parent)
    if mode=='prepare':
        status(folder,'Prepared')
        return
    logs={}
    configure(folder.parent,logs)
    from adapter import Adapter
    client=Adapter(folder,guide,status)
    try:
        await client.open()
        (runtime/'graphics-failure.txt').unlink(missing_ok=True)
        env=environment(cache,guide,client.own)
        env['BLOODSHOT_OVERLAY']=str(folder/'ranges')
        env['BLOODSHOT_LOGIN_NONCE']=client.nonce
        env.update(logs)
        proc=await asyncio.create_subprocess_exec(str(runtime/'Condemned2.exe'),'--instance','1',
            cwd=runtime,env=env,stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        code=await proc.wait()
        if code:raise ValueError(failure(code,runtime))
    finally:
        client.close()

def main(mode):
    with (HOME/'play.lock').open('a+b') as lock:
        lock.seek(0)
        try:
            if WINDOWS:
                import msvcrt
                msvcrt.locking(lock.fileno(),msvcrt.LK_NBLCK,1)
            else:
                import fcntl
                fcntl.flock(lock.fileno(),fcntl.LOCK_EX|fcntl.LOCK_NB)
        except OSError:raise ValueError('Close the other multiplayer copy first.')
        asyncio.run(run(mode))

if __name__=='__main__':
    try:main(sys.argv[1])
    except Exception as exc:
        text=message(exc)
        if not text.startswith('Close the other'):
            try:status(HOME,text)
            except OSError:pass
        notify(text)
        sys.exit(23)
