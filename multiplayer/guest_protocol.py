import struct

async def read(r,limit=262144):
    n, = struct.unpack('!I',await r.readexactly(4))
    if not 0<n<=limit: raise ValueError()
    return await r.readexactly(n)

def send(w,m):
    if w.is_closing() or w.transport.get_write_buffer_size()>524288:
        w.close()
        return
    w.write(struct.pack('!I',len(m))+m)

