import sys, pefile
pe=pefile.PE(sys.argv[1], fast_load=True); pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_IMPORT']])
for e in pe.DIRECTORY_ENTRY_IMPORT:
    n=e.dll.decode()
    if any(k in n.upper() for k in sys.argv[2:]):
        print(n, [ (i.name.decode() if i.name else f'#{i.ordinal}') + f'@{hex(i.address-pe.OPTIONAL_HEADER.ImageBase)}' for i in e.imports])
