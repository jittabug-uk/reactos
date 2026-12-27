"""Encode ONLY the standalone disk boot area (never the NTFS partition)."""
import pathlib,struct,sys,zlib
FIRST,COUNT=2048,204800
src,out=map(pathlib.Path,sys.argv[1:])
assert src.is_file() and not src.is_symlink()
body=bytearray();records=0
with src.open("rb") as f:
    for start,end in [(0,1),(1,FIRST),(FIRST,FIRST+1),(FIRST+1,FIRST+COUNT)]:
        for lba in range(start,end,128):
            count=min(128,end-lba);data=f.read(count*512)
            assert len(data)==count*512
            kind=0x100+data[0] if lba not in (0,FIRST) and data==data[:1]*len(data) else 0
            body+=struct.pack("<QII",lba,count,kind)
            if not kind:body+=data
            records+=1
assert len(body)+40<=32*1024*1024
out.write_bytes(struct.pack("<8sQQIIII",b"NINJABT1",FIRST,COUNT,records,len(body),zlib.crc32(body),0)+body)
print(f"Boot recipe: {records} bounded records, {len(body)} bytes")
