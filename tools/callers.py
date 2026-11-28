import sys, pefile, numpy as np, struct
exe=sys.argv[1]; pe=pefile.PE(exe, fast_load=True); data=open(exe,'rb').read()
pd=[s for s in pe.sections if s.Name.rstrip(b'\0')==b'.pdata'][0]
arr=np.frombuffer(data[pd.PointerToRawData:pd.PointerToRawData+pd.Misc_VirtualSize],dtype=np.uint32).reshape(-1,3)
text=[s for s in pe.sections if s.Name.rstrip(b'\0')==b'.text'][0]
tb=np.frombuffer(data[text.PointerToRawData:text.PointerToRawData+text.SizeOfRawData],dtype=np.uint8); tva=text.VirtualAddress
def func_of(rva):
    i=np.searchsorted(arr[:,0],rva,side='right')-1
    return int(arr[i,0]),int(arr[i,1])
d=tb[1:len(tb)-3].astype(np.int64)|(tb[2:len(tb)-2].astype(np.int64)<<8)|(tb[3:len(tb)-1].astype(np.int64)<<16)|(tb[4:].astype(np.int64)<<24)
d=np.where(d>=2**31,d-2**32,d); p=np.arange(len(d))
for a in sys.argv[2:]:
    rva=int(a,16); fs,fe=func_of(rva); print(f'{a}: function {hex(fs)}-{hex(fe)}')
    for kind,op in (('call',0xE8),('jmp',0xE9)):
        hits=np.nonzero((tb[:len(d)]==op)&(tva+p+5+d==fs))[0]
        for h in hits[:20]:
            c=tva+int(h); print(f'   {kind} from {hex(c)} in func {hex(func_of(c)[0])}')
