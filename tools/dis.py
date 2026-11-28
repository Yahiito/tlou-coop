import sys, pefile, capstone
exe=sys.argv[1]; start=int(sys.argv[2],16); n=int(sys.argv[3])
pe=pefile.PE(exe, fast_load=True); data=open(exe,'rb').read()
off=pe.get_offset_from_rva(start)
md=capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64); md.detail=False
# string lookup for rip refs
def s_at(rva):
    try:
        o=pe.get_offset_from_rva(rva); e=data.find(b'\0',o,o+120); b=data[o:e]
        if len(b)>=3 and all(32<=c<127 for c in b): return b.decode()
    except Exception: pass
for i,ins in enumerate(md.disasm(data[off:off+n*8], start)):
    if i>=n: break
    extra=''
    if 'rip' in ins.op_str:
        import re
        m=re.search(r'rip ([+-]) (0x[0-9a-f]+)',ins.op_str)
        if m:
            tgt=ins.address+ins.size+(int(m.group(2),16)*(1 if m.group(1)=='+' else -1))
            st=s_at(tgt); extra=f'   ; {hex(tgt)}'+(f' "{st}"' if st else '')
    print(f'{ins.address:08x}  {ins.mnemonic:6} {ins.op_str}{extra}')
