"""Make the reviewed C fixture import one *existing* named export by ordinal.
No execution or modification of external binaries; only the linked test PE.
"""
import struct
import sys
from pathlib import Path

path = Path(sys.argv[1])
data = bytearray(path.read_bytes())

def get(fmt, off):
    return struct.unpack_from("<" + fmt, data, off)[0]

pe = get("I", 60)
assert data[:2] == b"MZ" and data[pe:pe+4] == b"PE\0\0"
opt = pe + 24
assert get("H", opt) == 0x20b
sections = opt + get("H", pe+20)

def rva(address, size=1):
    for i in range(get("H", pe+6)):
        sec = sections + 40*i
        start, raw_size, raw = struct.unpack_from("<III", data, sec+12)
        if start <= address and address+size <= start+raw_size:
            assert raw+address-start+size <= len(data)
            return raw+address-start
    raise ValueError("RVA not in initialized section")

def name(address):
    p = rva(address)
    end = data.index(0, p, p+128)
    return bytes(data[p:end])

desc = rva(get("I", opt+120), 60)
changed = 0
for i in range(2):
    d = desc + 20*i
    if name(get("I", d+12)).lower() != b"ntdll.dll":
        continue
    lookup = rva(get("I", d), 16)
    iat = rva(get("I", d+16), 16)
    hint = get("Q", lookup)
    assert hint == get("Q", iat) and not get("Q", lookup+8) and not get("Q", iat+8)
    assert name(hint+2) == b"RtlInitUnicodeString"
    for off in (lookup, iat):
        struct.pack_into("<Q", data, off, (1 << 63) | 7)
    changed += 1
assert changed == 1 and data[desc+40:desc+60] == bytes(20)
path.write_bytes(data)
