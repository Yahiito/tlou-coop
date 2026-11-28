import sys,pefile
exe=sys.argv[1]; pe=pefile.PE(exe,fast_load=True); d=open(exe,'rb').read(); base=pe.OPTIONAL_HEADER.ImageBase
dsec=[s for s in pe.sections if s.Name.rstrip(b'\0')==b'.data'][0]
def fnv(s):
    h=0xcbf29ce484222325
    for c in s.encode(): h=((h^c)*0x100000001b3)&(2**64-1)
    return h
def q(rva): o=pe.get_offset_from_rva(rva); return int.from_bytes(d[o:o+8],'little')
for name in sys.argv[2:]:
    sid=fnv(name); b=sid.to_bytes(8,'little'); i=d.find(b, dsec.PointerToRawData, dsec.PointerToRawData+dsec.SizeOfRawData)
    if i<0: print(f'{name:34} sid={sid:#018x} NOT FOUND'); continue
    rva=pe.get_rva_from_offset(i); obj=q(rva-8)-base; fn=q(obj+8)-base
    print(f'{name:34} sid={sid:#018x} entry={rva:#x} obj={obj:#x} fn={fn:#x}')
