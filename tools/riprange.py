import sys, pefile, numpy as np
exe=sys.argv[1]; lo=int(sys.argv[2],16); hi=int(sys.argv[3],16)
pe=pefile.PE(exe, fast_load=True); data=open(exe,'rb').read()
text=[s for s in pe.sections if s.Name.rstrip(b'\0')==b'.text'][0]
tb=np.frombuffer(data[text.PointerToRawData:text.PointerToRawData+text.SizeOfRawData],dtype=np.uint8); tva=text.VirtualAddress
d=tb[:len(tb)-3].astype(np.int64)|(tb[1:len(tb)-2].astype(np.int64)<<8)|(tb[2:len(tb)-1].astype(np.int64)<<16)|(tb[3:].astype(np.int64)<<24)
d=np.where(d>=2**31,d-2**32,d); p=np.arange(len(d)); t=tva+p+4+d
for h in np.nonzero((t>=lo)&(t<hi))[0][:400]:
    print(hex(tva+int(h)), '->', hex(int(t[h])))
