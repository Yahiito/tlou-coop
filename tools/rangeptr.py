import sys, pefile, numpy as np
exe=sys.argv[1]; lo=int(sys.argv[2],16); hi=int(sys.argv[3],16)
pe=pefile.PE(exe, fast_load=True); data=open(exe,'rb').read(); base=pe.OPTIONAL_HEADER.ImageBase
for s in pe.sections:
    nm=s.Name.rstrip(b'\0').decode()
    if nm not in ('.rdata','.data'): continue
    b=data[s.PointerToRawData:s.PointerToRawData+s.SizeOfRawData]; b=b[:len(b)//8*8]
    a=np.frombuffer(b,dtype=np.uint64)
    idx=np.nonzero((a>=base+lo)&(a<base+hi))[0]
    for i in idx[:40]: print(nm, hex(s.VirtualAddress+int(i)*8), '->', hex(int(a[i])-base))
