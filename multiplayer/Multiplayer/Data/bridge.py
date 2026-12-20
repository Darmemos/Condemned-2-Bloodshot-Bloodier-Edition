"""Loopback adapter for one instance of the multiplayer build."""
import asyncio, hashlib, json, os, secrets, socket, ssl, time, sys
from guest_protocol import read,send
from collections import deque

LOCAL='127.0.0.1'
VIRTUAL=21000
PIN='1f4e01c58b58dea640852d7122d86a6139436a52ac57cb2482d1158e2a284874'
HOST='132.145.162.89'
VERSION='BloodshotMP1.2'
AUTO='mp-auto/1'
# Limit serialization delay for the first peer in a burst on slow uplinks.
# A larger individual message is still sent immediately and intact.
GROUP_BYTES=600
LOOP=socket.inet_aton(LOCAL)

def upstream(m,uid):
    # On compact packets the relay can derive addresses, port and player ID
    # from the TLS connection. Preserve the session ID and game's clock.
    if len(m)>=40 and m[4:7]==b'C2V' and m[7]&248==144:
        if m[24:30]!=uid[2:]:return None
        extra=4 if m[7]&2 else 0
        if len(m)<40+extra+(4 if m[7]&4 else 0):return None
        return b'C'+m[1:4]+m[7:12]+m[30:40]+m[40+extra:]
    if len(m)>=58 and m[4:8]==b'RXS3' and m[28:40]==b'RXLV'+uid:
        return b'F'+m[1:4]+m[8:12]+m[40:]
    return None

def downstream(m):
    # Virtualize at the recipient. Both layouts carry the six-byte random
    # player ID once. No persistent host IDs or network addresses are needed.
    if len(m)<15 or m[1]>=8 or max(m[2:4])>2:raise ValueError('Peer header')
    stub=b'U'+m[1:4]
    address=LOOP+(VIRTUAL+10*m[1]+1).to_bytes(2,'big')
    if m[:1]==b'F' and len(m)>=32:
        uid=m[8:14]
        return stub+b'RXS3'+m[4:8]+LOOP+address+uid+b'RXLV\x00\x09'+uid+m[14:]
    if m[:1]==b'C' and m[4]&248==144 and len(m)>=25+(4 if m[4]&4 else 0):
        return stub+b'C2V'+m[4:9]+address+m[9:15]*2+m[15:25]+(LOOP if m[4]&2 else b'')+m[25:]
    raise ValueError('Unsupported peer message')

class NameTaken(ValueError): pass
class LobbyFull(ValueError): pass
class AllRoomsFull(LobbyFull): pass
class WrongCertificate(ValueError): pass

async def link(room,name,ip=HOST,port=443,pin=PIN):
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.minimum_version=ssl.TLSVersion.TLSv1_3
    # Old relays ignore this extension. An explicit room is always exact.
    if room is None and ssl.HAS_ALPN:ctx.set_alpn_protocols([AUTO])
    # Private server. Check the exact DER fingerprint before sending any
    # application data. Never fall back to an unpinned connection.
    ctx.check_hostname=False
    ctx.verify_mode=ssl.CERT_NONE
    options={'ssl_shutdown_timeout':2} if sys.version_info>=(3,11) else {}
    r,w=await asyncio.wait_for(asyncio.open_connection(ip,port,ssl=ctx,**options),10)
    try:
        if hashlib.sha256(w.get_extra_info('ssl_object').getpeercert(True)).hexdigest()!=pin:
            raise WrongCertificate('Unexpected relay certificate. Check for a newer package.')
        auto=room is None and ssl.HAS_ALPN and w.get_extra_info('ssl_object').selected_alpn_protocol()==AUTO
        number=room if room is not None else (0 if auto else 1)
        send(w,json.dumps([VERSION,number,name]).encode())
        message=await asyncio.wait_for(read(r,1024),8)
        if message==b'Full':
            if auto:raise AllRoomsFull('All lobbies full')
            raise LobbyFull('Lobby full')
        if message==b'Name': raise NameTaken('That nickname is in use. Choose another.')
        if auto:
            slot,profile,number=json.loads(message)
            if type(number)!=int or not 1<=number<=3:raise ValueError('Relay room invalid')
        else:
            slot,profile=json.loads(message)
        if type(slot)!=int or not 0<=slot<8 or not isinstance(profile,dict) or profile.get('gamertag')!=name or not isinstance(profile.get('xuid'),str) or len(profile['xuid'])!=16:
            raise ValueError('Relay response invalid')
        client=Bridge(r,w,slot,profile)
        client.room=number
        return client
    except BaseException:
        w.close()
        raise

class Port(asyncio.DatagramProtocol):
    def __init__(self,b,seat,dest):
        self.b,self.seat,self.dest=b,seat,dest
    def datagram_received(self,data,addr):
        src=addr[1]-self.b.own
        if addr[0]==LOCAL and 0<=src<3 and 36<=len(data)<=16384 and data.startswith((b'RXS3',b'C2V')):
            self.b.forward(b'U'+bytes([self.seat,src,self.dest])+data)

class Bridge:
    def __init__(self,r,w,slot,profile):
        self.r,self.w,self.slot,self.profile=r,w,slot,profile
        self.uid=bytes.fromhex(profile['xuid'])
        self.token=secrets.token_urlsafe(32)
        self.ports={}
        self.pending={}
        self.rx=self.tx=self.seq=0
        self.input_bytes=self.framed_bytes=0
        self.received_before=self.received_after=0
        self.trace=lambda *args:None
        self.last=time.monotonic()
        self.echoes=deque()
        self.rtt=deque(maxlen=180)
        self._first_seat=None
        self._multi=False
        self._out=bytearray()
        self._scheduled=None
    def _flush(self):
        if self._scheduled:
            self._scheduled.cancel()
            self._scheduled=None
        if not self._out:return
        block=bytes(self._out)
        self._out.clear()
        if self.w.is_closing() or self.w.transport.get_write_buffer_size()>524288:
            self.w.close()
            return
        self.w.write(block)
    def _game(self,m):
        # No extra wait for point-to-point traffic. For a host, combine
        # writes that are ready in one event-loop turn into a TLS record.
        if self._first_seat is None:self._first_seat=m[1]
        if self._first_seat!=m[1]:self._multi=True
        if not self._multi:
            send(self.w,m)
            return
        if len(self._out)+4+len(m)>GROUP_BYTES:self._flush()
        if len(m)+4>=GROUP_BYTES:
            send(self.w,m)
            return
        self._out.extend(len(m).to_bytes(4,'big'))
        self._out.extend(m)
        if self._scheduled is None:
            self._scheduled=asyncio.get_running_loop().call_soon(self._flush)
    def forward(self,m):
        size=len(m)
        m=upstream(m,self.uid)
        if m is None:return
        self.input_bytes+=size+4
        self.framed_bytes+=len(m)+4
        self.tx+=1
        self._game(m)
    async def bind(self,port=None,own=None,base=None):
        # Explicit ports keep diagnostics deterministic. Auto mode tolerates another game or a VPN.
        loop=asyncio.get_running_loop()
        def udp(ip,number):
            sock=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
            try:
                if os.name=='nt': sock.setsockopt(socket.SOL_SOCKET,socket.SO_EXCLUSIVEADDRUSE,1)
                sock.bind((ip,number))
                sock.setblocking(False)
                return sock
            except BaseException:
                sock.close()
                raise
        self.lease=None
        for candidate in ([own] if own is not None else [*range(1000,1080,10),*range(17000,17500,10)]):
            # Hold the adjacent loopback port for this seat through game startup.
            # Testing the title ports alone races clients that have not opened multiplayer yet.
            lease=None
            try:
                lease=udp(LOCAL,candidate+3)
                for i in range(3):
                    udp('0.0.0.0',candidate+i).close()
            except OSError:
                if lease:lease.close()
                continue
            self.lease=lease
            self.own=candidate
            break
        else:raise OSError('No game ports available')
        for candidate in ([base] if base is not None else range(VIRTUAL,VIRTUAL+4800,100)):
            sockets={}
            try:
                for seat in range(8):
                    if seat==self.slot:continue
                    for i in range(3):
                        sockets[seat,i]=udp(LOCAL,candidate+seat*10+i)
            except OSError:
                for sock in sockets.values():sock.close()
                continue
            self.base=candidate
            break
        else:
            self.lease.close()
            raise OSError('No loopback ports available')
        try:
            while sockets:
                (seat,i),sock=sockets.popitem()
                try:
                    t,_=await loop.create_datagram_endpoint(lambda:Port(self,seat,i),sock=sock)
                except BaseException:
                    sock.close()
                    raise
                self.ports[seat,i]=t
            try:
                self.http=await asyncio.start_server(self.request,LOCAL,51429 if port is None else port,limit=8192)
            except OSError:
                if port is not None:raise
                self.http=await asyncio.start_server(self.request,LOCAL,0,limit=8192)
            self.port=self.http.sockets[0].getsockname()[1]
        except BaseException:
            for sock in sockets.values():sock.close()
            self.lease.close()
            for transport in self.ports.values():transport.close()
            self.ports.clear()
            raise
    async def api(self,method,path,body,auth):
        authorized=auth.isascii() and secrets.compare_digest(auth,'Bearer '+self.token)
        if not authorized and (method!='GET' or path not in ('/api/themes','/api/gamerpics','/api/titles')):
            return 401,{}
        if path.startswith('/api/account/'): return 403,{}
        if method=='POST' and path=='/api/profile':
            pic=body.get('gamerpic') if isinstance(body,dict) else None
            if type(pic) is not int or not 0<=pic<9:return 400,{}
            try:
                self.picture.write_text(str(pic),encoding='ascii')
            except OSError:return 500,{}
            self.profile['gamerpic']=pic
            return 200,{'profile':dict(self.profile)}
        if method=='POST' and path.split('?')[0]=='/api/sessions':
            info=bytearray.fromhex(body['info'])
            if len(info)!=60:return 400,{}
            info[8:16]=LOOP*2
            info[18:24]=self.uid[2:]
            info[24:36]=b'RXLV'+self.uid
            body=dict(body,info=info.hex().upper())
        self.seq+=1
        seq=self.seq.to_bytes(4,'big')
        fut=self.pending[seq]=asyncio.get_running_loop().create_future()
        try:
            m=b'H'+seq+json.dumps([method,path,body],separators=(',',':')).encode()
            if len(m)>32768:return 413,{}
            self._flush()
            send(self.w,m)
            code,obj=await asyncio.wait_for(fut,10)
            if code in (200,204) and method=='DELETE' and path.startswith('/api/sessions/'):
                self._flush()
                self._first_seat=None
                self._multi=False
            if code==200 and isinstance(obj,dict):
                if path=='/api/sync' and isinstance(obj.get('me'),dict) and obj['me'].get('xuid')==self.profile['xuid']:
                    obj['me']['gamerpic']=self.profile['gamerpic']
                for item in obj.get('sessions',[])+[obj.get('session',{})]:
                    if 'info' in item:
                        info=bytearray.fromhex(item['info'])
                        if len(info)!=60 or info[8:16]!=LOOP*2:raise ValueError('Unexpected host address.')
                        sender=(int.from_bytes(info[16:18],'big')-VIRTUAL-1)//10
                        if not 0<=sender<8:raise ValueError()
                        port=(self.own if sender==self.slot else self.base+10*sender)+1
                        info[16:18]=port.to_bytes(2,'big')
                        item['info']=info.hex().upper()
            return code,obj
        finally: self.pending.pop(seq,None)
    async def request(self,r,w):
        try:
            head=await asyncio.wait_for(r.readuntil(b'\r\n\r\n'),5)
            first,*lines=head.decode('latin1').split('\r\n')
            method,path,_=first.split()
            h={}
            for x in lines:
                if not x:continue
                k,v=x.split(':',1)
                k=k.strip().lower()
                if k in h:return
                h[k]=v.strip()
            size=int(h.get('content-length',0))
            if ('origin' in h or 'transfer-encoding' in h or 'sec-fetch-site' in h
                    or not 0<=size<=32768 or h.get('host') not in (LOCAL,f'{LOCAL}:{self.port}')):return
            body=json.loads(await asyncio.wait_for(r.readexactly(size),5)) if size else {}
            code,obj=await self.api(method,path,body,h.get('authorization',''))
            self.trace(method,path,code,body,obj)
            payload=b'' if code==204 else json.dumps(obj,separators=(',',':')).encode()
            w.write(f'HTTP/1.1 {code} OK\r\nContent-Type: application/json\r\nContent-Length: {len(payload)}\r\nConnection: close\r\n\r\n'.encode()+payload)
            await w.drain()
        except (OSError,EOFError,ValueError,RecursionError,asyncio.LimitOverrunError):pass
        finally:w.close()
    def deliver(self,m):
        seat,src,dst=m[1:4]
        if seat>=8 or seat==self.slot or max(src,dst)>2:return
        data=bytearray(m[4:])
        if data[:4]==b'RXS3':
            if len(data)<54 or data[8:16]!=LOOP*2:return
        elif data[:3]==b'C2V':
            if len(data)<36 or data[8:12]!=LOOP or (data[3]&2 and data[36:40]!=LOOP):return
        else:return
        pos=16 if data[:4]==b'RXS3' else 12
        data[pos:pos+2]=(self.base+10*seat+1).to_bytes(2,'big')
        self.ports[seat,src].sendto(data,(LOCAL,self.own+dst))
        self.rx+=1
    def _ping(self,now):
        if now-self.last>35:
            self.w.close()
            return False
        self._flush()
        if self.echoes is not None:
            # The existing ordered echoes have no IDs. Stop sampling on
            # ambiguity without interfering with gameplay or liveness checks.
            if len(self.echoes)>=4:self.echoes=None
            else:self.echoes.append(now)
        send(self.w,b'P')
        return True
    def summary(self):
        line=f'Game messages sent {self.tx}, received {self.rx}.'
        if not self.rtt:return line+' No relay timing samples.'
        values=sorted(self.rtt)
        n=len(values)
        median=(values[(n-1)//2]+values[n//2])/2
        if n==1:return line+f' One relay round-trip sample of {median:.1f} ms.'
        return (line+f' Relay round trip over the last {n} heartbeat samples'
                f' (10 s apart), median {median:.1f} ms, 95th percentile {values[(95*n-1)//100]:.1f} ms,'
                f' peak {values[-1]:.1f} ms. This measures the relay path only.')
    async def pulse(self):
        while True:
            await asyncio.sleep(10)
            if not self._ping(time.monotonic()):return
    async def pump(self):
        heartbeat=asyncio.create_task(self.pulse())
        try:
            while True:
                m=await read(self.r,65536)
                self.last=time.monotonic()
                if m==b'P' and self.echoes:
                    self.rtt.append((self.last-self.echoes.popleft())*1000)
                elif m[:1] in (b'C',b'F'):
                    game=downstream(m)
                    self.received_before+=len(game)+4
                    self.received_after+=len(m)+4
                    self.deliver(game)
                elif m[:1]==b'H':
                    fut=self.pending.get(m[1:5])
                    if fut and not fut.done():fut.set_result(json.loads(m[5:]))
        finally:
            heartbeat.cancel()
            for fut in list(self.pending.values()):
                if not fut.done():fut.set_exception(ConnectionError('Disconnected'))
    def close(self):
        self._flush()
        if getattr(self,"lease",None):self.lease.close()
        for t in self.ports.values():t.close()
        if hasattr(self,'http'):self.http.close()
        self.w.close()
        if hasattr(self,'path'):
            try:self.path.unlink(missing_ok=True)
            except OSError:pass
