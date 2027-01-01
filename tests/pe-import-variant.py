#!/usr/bin/env python3
"""Exercise valid PE import metadata variants on the actual linked API fixture."""
import pathlib
import struct
import sys

path = pathlib.Path(sys.argv[1])
data = bytearray(path.read_bytes())
u16 = lambda p: struct.unpack_from("<H", data, p)[0]
u32 = lambda p: struct.unpack_from("<I", data, p)[0]
pe = u32(60)
opt = pe + 24
assert data[pe:pe+4] == b"PE\0\0" and u16(opt) == 0x20B
sections = opt + u16(pe + 20)

def offset(rva, length):
    for i in range(u16(pe + 6)):
        p = sections + 40*i
        size, base, raw, pos = struct.unpack_from("<IIII", data, p+8)
        if base <= rva and rva-base+length <= min(size, raw):
            assert pos+rva-base+length <= len(data)
            return pos+rva-base
    raise ValueError("invalid RVA")

# Confirm the generated runtime function points to the correct code and unwind info.
assert u32(opt+140) == 12  # directory 3 Size
pdata = offset(u32(opt+136), 12)
begin, end, unwind = struct.unpack_from("<III", data, pdata)
assert begin == u32(opt+16) and end > begin
assert data[offset(begin, end-begin):offset(begin, end-begin)+4] == bytes([0x48,0x83,0xec,0x28])
assert data[offset(unwind, 8):offset(unwind, 8)+8] == bytes([1,4,1,0,4,0x42,0,0])
desc = offset(u32(opt+120), 40)
ilt, stamp, forward, name, iat = struct.unpack_from("<IIIII", data, desc)
assert ilt and iat and not stamp and not forward and data[desc+20:desc+40] == bytes(20)
assert u32(opt+208) == iat and u32(opt+212) == 16
assert data[offset(ilt, 16):offset(ilt, 16)+16] == data[offset(iat, 16):offset(iat, 16)+16]
namepos = offset(name, 13)
assert data[namepos:namepos+13] == b"kernel32.dll\0"
# Valid unbound FirstThunk lookup; only the descriptor records are described
# by directory 1. Directory 12 is optional, inferred from the terminated IAT.
struct.pack_into("<I", data, desc, 0)
struct.pack_into("<I", data, opt+124, 40)
struct.pack_into("<II", data, opt+208, 0, 0)
data[namepos:namepos+13] = b"KERNEL32.DLL\0"
# Clear the optional image checksum, as this is a normal unsigned EXE.
struct.pack_into("<I", data, opt+64, 0)
path.write_bytes(data)
