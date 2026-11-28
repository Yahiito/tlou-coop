import sys
data=open(sys.argv[1],'rb').read()
def fnv1a64(s):
    h=0xcbf29ce484222325
    for c in s: h=((h^c)*0x100000001b3)&0xFFFFFFFFFFFFFFFF
    return h
def fnv164(s):
    h=0xcbf29ce484222325
    for c in s: h=((h*0x100000001b3)&0xFFFFFFFFFFFFFFFF)^c
    return h
def mkcrc(poly,refl,init,xorout):
    tbl=[]
    for i in range(256):
        if refl:
            c=i
            for _ in range(8): c=(c>>1)^poly if c&1 else c>>1
        else:
            c=i<<56
            for _ in range(8): c=((c<<1)^poly if c&(1<<63) else c<<1)&0xFFFFFFFFFFFFFFFF
        tbl.append(c)
    def f(s):
        c=init
        for b in s:
            if refl: c=tbl[(c^b)&0xff]^(c>>8)
            else: c=tbl[((c>>56)^b)&0xff]^((c<<8)&0xFFFFFFFFFFFFFFFF)
        return c^xorout
    return f
F={'fnv1a64':fnv1a64,'fnv1-64':fnv164,
   'crc64ecma':mkcrc(0x42F0E1EBA9EA3693,False,0,0),
   'crc64xz':mkcrc(0xC96C5795D7870F42,True,0xFFFFFFFFFFFFFFFF,0xFFFFFFFFFFFFFFFF),
   'crc64iso':mkcrc(0xD800000000000000,True,0xFFFFFFFFFFFFFFFF,0xFFFFFFFFFFFFFFFF),
   'crc64ecma-init1':mkcrc(0x42F0E1EBA9EA3693,False,0xFFFFFFFFFFFFFFFF,0xFFFFFFFFFFFFFFFF),
   'crc64xz-noinit':mkcrc(0xC96C5795D7870F42,True,0,0)}
names=[b'ellie',b'tess',b'joel',b'player',b'npc-request-stick-drive',b'buddy',b'stick-drive',b'tommy',b'bill']
for nm,f in F.items():
    hits=[(n.decode(),data.count(f(n).to_bytes(8,'little'))) for n in names]
    tot=sum(c for _,c in hits)
    print(f'{nm:18} total={tot} {hits}')
