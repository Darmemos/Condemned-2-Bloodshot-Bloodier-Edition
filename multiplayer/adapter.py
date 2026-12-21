"""Windows Guide adapter. Native Guide handles RexLiveless over HTTPS.
The room connection is acquired only after sign-in. No account password or
external bearer token is accepted by this adapter.
"""
import asyncio, os, re, secrets
from datetime import datetime, timezone
import bridge
from mp_files import replace
from collections import deque

class Adapter:
    bind=bridge.Bridge.bind
    request=bridge.Bridge.request
    slot=-1
    def __init__(self,folder,guide,status):
        self.folder,self.guide,self.status=folder,guide,status
        self.ports={}
        self.nonce=secrets.token_urlsafe(32)
        self.client=self.task=None
        self.lock=asyncio.Lock()
        self.closed=False
        self.cleanup=None
        self.lobby_revision=0
        self.last_listing=None
        self.events=deque(maxlen=64) if os.getenv('C2_DIAGNOSTICS')=='1' else None
        self.reset_host()

    def reset_host(self):
        self.advertised=None
        self.generation=0
        self.retired=0

    def event(self,text):
        if self.events is None:return
        # Fixed labels and counts only. Keep the last transitions after sign-out.
        stamp=datetime.now(timezone.utc).isoformat(timespec='milliseconds').replace('+00:00','Z')
        self.events.append(stamp+' '+text)
        try:
            replace(self.folder/'matchmaking.txt',('\n'.join(self.events)+'\n').encode())
        except OSError:pass

    def cancel_cleanup(self):
        self.lobby_revision+=1
        if self.cleanup:
            self.cleanup.cancel()
            self.cleanup=None

    async def remove(self,c,path,auth,first):
        # Only native leave or confirmed absence can retire a listing.
        # The bridge sends synchronously before awaiting its reply, so a later
        # publication on this connection always follows any in-flight delete.
        for delay in (0,.35,1,2):
            if delay:await asyncio.sleep(delay)
            if self.client is not c or self.closed:return
            try:
                async with asyncio.timeout(2):
                    result=await c.api('DELETE',path,{},auth)
            except (OSError,EOFError):
                result=(503,{})
            if self.client is not c or self.closed or self.cleanup is not asyncio.current_task():
                return
            if not first.done():first.set_result(result)
            code=result[0]
            self.event(('Retry leave ' if delay else 'Leave ')+str(code))
            if self.client is c and code in (200,204,404) and self.advertised==path.rsplit('/',1)[1].upper():
                self.last_listing=self.advertised=None
            if code not in (408,500,502,503,504):return
        self.event('Leave unconfirmed. Sign out and reconnect if hosting is blocked.')

    def cleanup_done(self,task,first):
        if self.cleanup is task:self.cleanup=None
        if not first.done():first.set_result((503,{}))
        if not task.cancelled() and task.exception():
            self.event('Leave failed locally')

    def forward(self,m):
        if self.client:self.client.forward(m)

    def note(self,s):
        try:self.status(self.folder,s)
        except OSError:pass

    async def open(self):
        await self.bind(port=0)
        replace(self.guide/'lan-server.txt',f'127.0.0.1:{self.port}'.encode())
        self.note("Open Multiplayer and sign in to RexLiveless.")

    async def _connect(self,name,pic,room=None):
        for attempt in range(3):
            c=pump=None
            try:
                for number in ((room,) if room else (None,2,3)):
                    try:
                        c=await bridge.link(number,name)
                        break
                    except bridge.AllRoomsFull:raise
                    except bridge.LobbyFull:
                        if room or number==3:raise
                c.own,c.base=self.own,self.base
                # The native HTTPS login supplies the account picture. Legacy
                # picture files may be stale, unreadable or from another PC.
                c.profile['gamerpic']=pic if 0<=pic<9 else 0
                pump=asyncio.create_task(c.pump())
                code,info=await c.api('POST','/api/sync',{},'Bearer '+c.token)
                if code!=200 or not isinstance(info,dict) or info.get('me')!=c.profile:
                    raise ValueError('Unexpected relay profile')
                return c,pump
            except BaseException as exc:
                if pump:
                    pump.cancel()
                    await asyncio.gather(pump,return_exceptions=True)
                if c:c.close()
                if attempt==2 or not isinstance(exc,(ConnectionError,EOFError,asyncio.TimeoutError)):raise
                await asyncio.sleep((.15+.001*secrets.randbelow(151))*(2**attempt))

    def detach(self):
        self.cancel_cleanup()
        self.last_listing=None
        self.reset_host()
        if self.client:
            c,self.client=self.client,None
            self.task.cancel()
            c.ports={}
            c.close()
            self.note('Signed out. '+c.summary())

    def ended(self,task):
        if not task.cancelled():task.exception()
        if self.client and self.task is task:
            self.detach()
            self.note('Connection interrupted. Sign in again.')

    async def api(self,method,path,body,auth):
        if self.closed or not auth.isascii():return 403,{}
        if method=='POST' and path=='/local/join':
            if not secrets.compare_digest(auth,'Bearer '+self.nonce):return 403,{}
            if type(body)!=dict or set(body) not in ({'gamertag','gamerpic'},{'gamertag','gamerpic','room'}):return 400,{}
            room=body.get('room')
            if 'room' in body and (type(room)!=int or not 1<=room<=3):return 400,{}
            name,pic=body['gamertag'],body['gamerpic']
            if (type(pic)!=int or type(name)!=str or not re.fullmatch('[A-Za-z][A-Za-z0-9 ]{0,14}',name)
                or '  ' in name or name.endswith(' ')):return 400,{}
            if self.client and not self.task.done() and self.client.profile['gamertag']==name:
                # A late loopback response can leave the native caller without
                # its ticket. Only an authenticated retry for the same account
                # and launch may recover it. Do not change profile or room.
                if room and room!=self.client.room:return 409,{'error':'Sign out before changing rooms.'}
                return 200,dict(token=self.client.token,profile=dict(self.client.profile),room=self.client.room)
            if self.lock.locked() or self.client:return 409,{'error':'Sign out before switching accounts.'}
            async with self.lock:
                try:c,t=await asyncio.wait_for(self._connect(name,pic,room),7)
                except bridge.NameTaken:return 409,{'error':'This gamertag is already in the room. Close the other session first.'}
                except bridge.LobbyFull:return 409,{'error':f'Room {room} is full. Choose another room.' if room else 'All rooms are full.'}
                except bridge.WrongCertificate:return 503,{'error':'Relay certificate changed. Connection refused.'}
                except (OSError,EOFError,ValueError,asyncio.TimeoutError):return 503,{'error':'RexLiveless accepted your profile. Community relay unavailable. Retry with the saved profile.'}
                if self.closed:
                    t.cancel()
                    c.close()
                    return 503,{}
                c.ports=self.ports
                self.client,self.task=c,t
                t.add_done_callback(self.ended)
                self.note(f'Online - room {c.room}')
                return 200,dict(token=c.token,profile=dict(c.profile),room=c.room)
        if method=='GET' and path in ('/api/themes','/api/gamerpics','/api/titles'):
            return 200,{path.split('/')[-1]:[],'version':'lan'}
        c=self.client
        if not c or not secrets.compare_digest(auth,'Bearer '+c.token):return 401,{}
        if method=='POST' and path=='/local/leave':
            self.detach()
            return 204,{}
        if method=='POST' and path=='/api/profile':
            # Mirror a confirmed account change for this session's sync replies.
            pic=body.get('gamerpic') if isinstance(body,dict) else None
            if type(pic)!=int or not 0<=pic<9:return 400,{}
            c.profile['gamerpic']=pic
            return 200,{'profile':dict(c.profile)}
        if not re.fullmatch(r'/api/(?:profile|sync|titles/534507EF/report|sessions(?:/[0-9a-fA-F]{16}(?:/qos)?)?)(?:\?.*)?',path):
            return 403,{}
        base=path.partition('?')[0]
        if method=='POST' and base=='/api/sync' and isinstance(body,dict) and '_c2_absent_through' in body:
            body=body.copy()
            retired=body.pop('_c2_absent_through')
            if type(retired)!=int or not 0<=retired<2**64:return 400,{}
            self.retired=max(self.retired,retired)
            if self.advertised and 0<self.generation<=self.retired and not self.cleanup:
                self.event('Game released host session, confirming removal')
                self.start_cleanup(c,'/api/sessions/'+self.advertised,auth)
        if method=='DELETE' and re.fullmatch('/api/sessions/[0-9a-fA-F]{16}',base):
            return await self.start_cleanup(c,base,auth)
        publishing=method=='POST' and base=='/api/sessions'
        if publishing:
            if not isinstance(body,dict) or not isinstance(body.get('id'),str) or not re.fullmatch('[0-9a-fA-F]{16}',body['id']):
                return 400,{}
            body=body.copy()
            previous=self.advertised
            if '_c2_rev' in body:
                gen=body.pop('_c2_rev')
                if type(gen)!=int or not 0<gen<2**64:return 400,{}
                if gen<=max(self.retired,self.generation):return 409,{}
                self.generation=gen
                self.advertised=body['id'].upper()
            elif self.generation or self.retired:
                return 400,{}
            self.cancel_cleanup()
            revision=self.lobby_revision
            started=asyncio.get_running_loop().time()
        else:
            return await self.forward_directory(c,method,path,body,auth,base,None,None)
        try:
            # Stay within the native five-second deadline, including a retry.
            async with asyncio.timeout(4):
                result=await self.forward_directory(c,method,path,body,auth,base,revision,started)
                # A rejected create never acquired ownership. Preserve any
                # earlier unconfirmed listing on this connection instead.
                if (result[0] in (400,401,403,409) and self.client is c
                        and self.lobby_revision==revision):
                    self.advertised=previous
                return result
        except (OSError,EOFError):
            if self.client is c:self.event('Publish reply unconfirmed')
            return 503,{}

    def start_cleanup(self,c,base,auth):
        self.cancel_cleanup()
        first=asyncio.get_running_loop().create_future()
        self.cleanup=asyncio.create_task(self.remove(c,base,auth,first))
        self.cleanup.add_done_callback(lambda task:self.cleanup_done(task,first))
        return first

    async def forward_directory(self,c,method,path,body,auth,base,revision,started):
        publishing=revision is not None
        code,obj=await c.api(method,path,body,auth)
        # SessionCreate advertises before adding members. Never replay a slot
        # update. Give the previous host's first leave retry (350 ms) time to land.
        if (publishing and code==409 and self.client is c and revision==self.lobby_revision
                and body['id'].upper()!=self.last_listing and not body.get('filled_public',0)
                and not body.get('filled_private',0)
                and asyncio.get_running_loop().time()-started<1):
            self.event('Create conflict, waiting for host change')
            await asyncio.sleep(.65)
            if self.client is c and revision==self.lobby_revision and not self.closed:
                code,obj=await c.api(method,path,body,auth)
        if publishing and (self.client is not c or revision!=self.lobby_revision):return 409,{}
        if publishing and code==200:self.last_listing=body['id'].upper()
        if self.events is None:return code,obj
        if base=='/api/sessions' and self.client is c:
            if method=='GET' and code==200:
                self.event('Relay search results '+str(len(obj.get('sessions',[]))))
            elif method=='POST' and code==200:
                self.event('Publish '+str(code)+' public slots used '+
                           str(body.get('filled_public',0))+'/'+str(body.get('slots_public',0)))
            else:self.event('Directory status '+str(code))
        elif method=='POST' and base.endswith('/qos') and code==200 and self.client is c:
            data=body.get('data','')
            if isinstance(data,str) and data[:10].upper()=='52584C5101':
                self.event('Listener '+('enabled' if data[10:12]=='01' else 'disabled'))
        return code,obj

    def close(self):
        self.closed=True
        self.detach()
        if getattr(self,'lease',None):self.lease.close()
        if hasattr(self,'http'):self.http.close()
        for t in self.ports.values():t.close()
