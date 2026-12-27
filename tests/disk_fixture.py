"""Synthetic read-only transport and partition fixtures, never real disks."""
import pathlib, struct, sys, zlib
N=2048
def mbr_image():
    data=bytearray(N*512)
    data[:446]=(bytes(range(256))*2)[:446]
    struct.pack_into("<B3xB3xII",data,446,0x80,0x07,64,128)
    data[510:512]=b"\x55\xaa"
    return data
def gpt_image():
    data=bytearray(N*512)
    struct.pack_into("<B3xB3xII",data,446,0,0xEE,1,N-1)
    data[510:512]=b"\x55\xaa"
    entries=bytearray(128*128)
    # Microsoft basic data GUID, then distinct synthetic unique partition GUID.
    entries[:16]=bytes.fromhex("a2a0d0ebe5b9334487c068b6b72699c7")
    entries[16:32]=bytes(range(1,17))
    struct.pack_into("<QQQ",entries,32,64,191,0)
    entries[56:70]="Fixture".encode("utf-16-le")
    ecrc=zlib.crc32(entries)
    data[2*512:34*512]=entries
    data[(N-33)*512:(N-1)*512]=entries
    def header(here,backup,array):
        h=bytearray(512)
        struct.pack_into("<8sIIIIQQQQ16sQIII",h,0,b"EFI PART",0x10000,92,0,0,here,backup,34,N-34,
                         bytes(range(17,33)),array,128,128,ecrc)
        struct.pack_into("<I",h,16,zlib.crc32(h[:92]))
        return h
    data[512:1024]=header(1,N-1,2)
    data[(N-1)*512:]=header(N-1,1,N-33)
    return data
def fnv(data):
    value=2166136261
    for b in data[:512]:value=((value^b)*16777619)&0xffffffff
    return value
if __name__=="__main__":
    out=pathlib.Path(sys.argv[1]);out.mkdir(parents=True,exist_ok=True)
    (out/"mbr-test.raw").write_bytes(mbr_image())
    (out/"gpt-test.raw").write_bytes(gpt_image())
