"""Copy a PE and mark the named sections as code (CODE | EXECUTE | READ, plus WRITE if it had it).

The 2017 Empire Earth.exe (SecuROM removed) declares every section as initialised data,
.text included, so pcrecomp finds no code in it.

    python tools/mark_code.py <in.exe> <out.exe> .text [.cms_t …]
"""
import struct
import sys

IMAGE_SCN_CNT_CODE, IMAGE_SCN_MEM_EXECUTE, IMAGE_SCN_MEM_READ = 0x20, 0x20000000, 0x40000000
IMAGE_SCN_CNT_INITIALIZED_DATA = 0x40

src, dst, names = sys.argv[1], sys.argv[2], {n.encode() for n in sys.argv[3:]}
data = bytearray(open(src, 'rb').read())
pe = struct.unpack_from('<I', data, 0x3C)[0]
nsec = struct.unpack_from('<H', data, pe + 6)[0]
sec_tab = pe + 24 + struct.unpack_from('<H', data, pe + 20)[0]
for i in range(nsec):
    off = sec_tab + 40 * i
    name = bytes(data[off:off + 8]).rstrip(b'\0')
    if name in names:
        ch = struct.unpack_from('<I', data, off + 36)[0]
        new = (ch & ~IMAGE_SCN_CNT_INITIALIZED_DATA) | IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ
        struct.pack_into('<I', data, off + 36, new)
        print(f"{name.decode():8} {ch:#010x} -> {new:#010x}")
        names.discard(name)
if names:
    raise SystemExit(f"not found: {sorted(n.decode() for n in names)}")
open(dst, 'wb').write(data)
