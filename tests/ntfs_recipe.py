"""Build compact, geometry-specific blank NTFS metadata recipes.

Inputs are exclusively freshly-created sparse regular files, not block devices
or user volumes. mkntfs supplies the layout; ntfscat reads the allocation bitmap.
A recipe includes every allocated cluster (even zero-filled ones), and both boot
sectors. A separately reconstructed sparse volume is checked with NTFS utilities.
"""
import pathlib, struct, subprocess, sys, tempfile, zlib
from log_seed import seed

MAGIC=b"NINJANT1"
HEAD=struct.Struct("<8sQQIIII")
REC=struct.Struct("<QII")
BATCH=128
GEOMETRIES={"small":(4096,131072),"acer":(206848,468652032)}

def checks(path):
    for cmd in (["ntfsfix","-n",str(path)],["ntfsinfo","-m",str(path)],["ntfsls","-a",str(path)]):
        subprocess.run(cmd,check=True)

def parse(data):
    magic,start,sectors,n,size,crc,zero=HEAD.unpack_from(data)
    assert magic==MAGIC and zero==0 and size==len(data)-HEAD.size and zlib.crc32(data[HEAD.size:])==crc
    off=HEAD.size;end=0
    for i in range(n):
        lba,count,kind=REC.unpack_from(data,off);off+=REC.size
        assert 1<=count<=BATCH and lba>=end and lba+count<=sectors
        if kind==0:
            payload=data[off:off+count*512];off+=count*512
            assert len(payload)==count*512
        else:
            assert 0x100<=kind<=0x1ff
            payload=bytes([kind&255])*(count*512)
        yield lba,payload
        end=lba+count
    assert off==len(data) and end==sectors

def make(name,out):
    start,sectors=GEOMETRIES[name]
    assert sectors<2**32 and start+sectors<=2**32
    with tempfile.TemporaryDirectory(prefix="ninja-ntfs-") as td:
        td=pathlib.Path(td);src=td/"blank.raw";rebuilt=td/"reconstructed.raw"
        with src.open("wb") as f:f.truncate(sectors*512)
        subprocess.run(["mkntfs","-F","-Q","-L","NINJA-OS","-c","4096","-s","512",
                        "-p",str(start),"-H","255","-S","63",str(src)],check=True)
        report=td/"NINJALOG.BIN";report.write_bytes(seed())
        subprocess.run(["ntfscp","-f",str(src),str(report),"/NINJALOG.BIN"],check=True)
        catalog=td/"NINJAAPP.BIN";catalog.write_bytes(seed(b"NINJAA01"))
        subprocess.run(["ntfscp","-f",str(src),str(catalog),"/NINJAAPP.BIN"],check=True)
        checks(src)
        bitmap=subprocess.check_output(["ntfscat","-i","6",str(src)])
        with src.open("rb") as f:
            boot=f.read(512);f.seek((sectors-1)*512);backup=f.read(512)
            assert boot[3:11]==b"NTFS    " and boot[11:14]==b"\x00\x02\x08"
            assert struct.unpack_from("<I",boot,28)[0]==start and boot[510:]==b"\x55\xaa"
            assert boot==backup, "primary and final backup VBR differ"
            total=struct.unpack_from("<Q",boot,40)[0]
            assert sectors-1<=total<=sectors
            clusters=total//8
            assert len(bitmap)>=(clusters+7)//8 and bitmap[0]&1
            # Enumerate set bits only, merge consecutive allocated clusters.
            runs=[]
            for byte_index,value in enumerate(bitmap[:(clusters+7)//8]):
                while value:
                    bit=(value&-value).bit_length()-1
                    value&=value-1
                    c=byte_index*8+bit
                    if c>=clusters:continue
                    if runs and c==runs[-1][1]:runs[-1][1]+=1
                    else:runs.append([c,c+1])
            body=bytearray();count=0;written=0
            def append(lba,payload):
                nonlocal count,written
                assert payload and len(payload)%512==0 and len(payload)<=BATCH*512
                n=len(payload)//512;one=payload[0]
                if payload==bytes([one])*len(payload):body.extend(REC.pack(lba,n,0x100|one))
                else:body.extend(REC.pack(lba,n,0));body.extend(payload)
                count+=1;written+=len(payload)
            append(0,boot)
            for lo,hi in runs:
                lba=max(1,lo*8);end=min(sectors-1,hi*8)
                while lba<end:
                    n=min(BATCH,end-lba);f.seek(lba*512);raw=f.read(n*512)
                    assert len(raw)==n*512
                    append(lba,raw);lba+=n
            append(sectors-1,backup)
            assert count<=65536 and len(body)<=64*1024*1024
            recipe=HEAD.pack(MAGIC,start,sectors,count,len(body),zlib.crc32(body),0)+body
            # Decode every extent into a separate sparse file, independently
            # verify source bytes and NTFS tools' interpretation.
            with rebuilt.open("w+b") as g:
                g.truncate(sectors*512)
                for lba,payload in parse(recipe):
                    f.seek(lba*512);assert f.read(len(payload))==payload
                    g.seek(lba*512);g.write(payload)
            checks(rebuilt)
            subprocess.run([str(out.parent / "ntfs-image-test"),str(rebuilt),"report"],check=True)
            subprocess.run([str(out.parent / "ntfs-image-test"),str(rebuilt),"apps"],check=True)
            assert subprocess.check_output(["ntfscat",str(rebuilt),"/NINJAAPP.BIN"])==seed(b"NINJAA01")
            assert subprocess.check_output(["ntfscat",str(rebuilt),"/NINJALOG.BIN"])==seed()
            assert subprocess.check_output(["ntfscat","-i","6",str(rebuilt)])==bitmap
            out.write_bytes(recipe)
            print(f"PASS: {name} NTFS recipe start={start} sectors={sectors}, {count} extents, {written} metadata bytes, {len(recipe)} recipe bytes")

if __name__=="__main__":
    out=pathlib.Path(sys.argv[1]);out.mkdir(parents=True,exist_ok=True)
    for name in GEOMETRIES:make(name,out/f"ntfs-{name}.ntr")
