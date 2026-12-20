import asyncio, struct

async def read(r,limit=262144):
    n, = struct.unpack('!I',await r.readexactly(4))
    if not 0<n<=limit: raise ValueError()
    return await r.readexactly(n)

def send(w,m):
    if w.is_closing() or w.transport.get_write_buffer_size()>524288:
        w.close()
        return
    w.write(struct.pack('!I',len(m))+m)

def game(m):
    return 7<=len(m)<=16387 and m[:1]==b'U' and max(m[1:3])<3 and m[3:].startswith((b'RXS3',b'C2V'))
