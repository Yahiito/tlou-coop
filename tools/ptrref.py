import sys, pefile, numpy as np
exe=sys.argv[1]; pe=pefile.PE(exe, fast_load=True); data=open(exe,'rb').read(); base=pe.OPTIONAL_HEADER.ImageBase
text=[s for s in pe.sections if s.Name.rstrip(b'\0')==b'.text'][0]
tb=np.frombuffer(data[text.PointerToRawData:text.PointerToRawData+text.SizeOfRawData],dtype=np.uint8); tva=text.VirtualAddress
d=tb[:len(tb)-3].astype(np.int64)|(tb[1:len(tb)-2].astype(np.int64)<<8)|(tb[2:len(tb)-1].astype(np.int64)<<16)|(tb[3:].astype(np.int64)<<24)
d=np.where(d>=2**31,d-2**32,d); p=np.arange(len(d))
for a in sys.argv[2:]:
    rva=int(a,16)
    q=(base+rva).to_bytes(8,'little'); offs=[]; i=data.find(q)
    while i>=0 and len(offs)<10: offs.append(hex(pe.get_rva_from_offset(i))); i=data.find(q,i+1)
    rip=[hex(tva+int(h)-3) for h in np.nonzero(tva+p+4+d==rva)[0][:10]]
    print(a,'abs-ptr at',offs,'rip-refs at',rip)
