import sys, pefile, datetime
for p in sys.argv[1:]:
    pe = pefile.PE(p, fast_load=True)
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_RESOURCE'], pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_IMPORT']])
    ts = pe.FILE_HEADER.TimeDateStamp
    print(p.split('/')[-1], hex(ts), datetime.datetime.utcfromtimestamp(ts))
    for fi in getattr(pe,'FileInfo',[]) or []:
        for e in fi:
            for st in getattr(e,'StringTable',[]):
                for k,v in st.entries.items(): print('  ',k.decode(),'=',v.decode())
    print('  imports:', sorted({i.dll.decode() for i in getattr(pe,'DIRECTORY_ENTRY_IMPORT',[])}))
    print('  sections:', [(s.Name.rstrip(b'\0').decode(), hex(s.Misc_VirtualSize)) for s in pe.sections])
