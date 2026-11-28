import sys, pefile, numpy as np
exe=sys.argv[1]; targets=sys.argv[2:]
pe=pefile.PE(exe, fast_load=True); base=pe.OPTIONAL_HEADER.ImageBase
data=open(exe,'rb').read()
def sec(name): return [s for s in pe.sections if s.Name.rstrip(b'\0')==name][0]
text=sec(b'.text'); t0=text.PointerToRawData; tsz=text.SizeOfRawData; tva=text.VirtualAddress
tb=np.frombuffer(data[t0:t0+tsz],dtype=np.uint8)
for s in targets:
    b=s.encode()+b'\0'
    off=data.find(b'\0'+b)+1 if data.find(b'\0'+b)>=0 else data.find(b)
    rva=pe.get_rva_from_offset(off)
    # rip-relative disp32 at position p (end of instr at p+4): target = tva+p+4+disp
    d=tb[:len(tb)-3].astype(np.int64)|(tb[1:len(tb)-2].astype(np.int64)<<8)|(tb[2:len(tb)-1].astype(np.int64)<<16)|(tb[3:].astype(np.int64)<<24)
    d=np.where(d>=2**31,d-2**32,d)
    p=np.arange(len(d))
    hits=np.nonzero(tva+p+4+d==rva)[0]
    print(f"{s!r} rva={hex(rva)} refs={[hex(tva+h-3) for h in hits]}")
