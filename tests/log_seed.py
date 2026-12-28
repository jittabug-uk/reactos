"""Create the reserved, fully initialized two-slot log file (not a filesystem)."""
import pathlib, struct, sys, zlib

SIZE=65536
SLOT=SIZE//2

def seed(magic=b"NINJAL01"):
    assert magic in (b"NINJAL01",b"NINJAA01")
    data=bytearray(SIZE)
    for off in (0,SLOT):
        struct.pack_into("<8sQIII",data,off,magic,0,0,0,0)
        struct.pack_into("<I",data,off+28,zlib.crc32(data[off:off+28]))
    return bytes(data)

def latest(data,expected_magic=b"NINJAL01"):
    assert len(data)==SIZE
    slots=[]
    for off in (0,SLOT):
        magic,seq,length,dropped,crc,headcrc=struct.unpack_from("<8sQIIII",data,off)
        if magic!=expected_magic or length>16384 or zlib.crc32(data[off:off+28])!=headcrc:continue
        text=data[off+512:off+512+length]
        if zlib.crc32(text)==crc:slots.append((seq,length,dropped,crc,text))
    if not slots:raise ValueError("no valid report slot")
    return max(slots,key=lambda x:x[0])

if __name__=="__main__":
    pathlib.Path(sys.argv[1]).write_bytes(seed(b"NINJAA01" if sys.argv[1].endswith("/NINJAAPP.BIN") else b"NINJAL01"))
