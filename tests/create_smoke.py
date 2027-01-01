"""Host and guest validation of the limited native NTFS creator.
Only temporary regular disk image files are used. No real device access.
"""
import json,pathlib,re,socket,struct,subprocess,sys,tempfile,time
from ntfs_recipe import parse,GEOMETRIES
from log_seed import seed

build=pathlib.Path(sys.argv[1]).resolve()
out=pathlib.Path(sys.argv[2]).resolve();out.mkdir(parents=True,exist_ok=True)
payload=b"ninja-os native resident file"
def fnv(data):
    h=2166136261
    for b in data:h=((h^b)*16777619)&0xffffffff
    return f"{h:08X}"
def run(args):return subprocess.check_output(list(map(str,args)),stderr=subprocess.STDOUT)
def volume(path,kind):
    _,length=GEOMETRIES[kind]
    with path.open("w+b") as f:
        f.truncate(length*512)
        for lba,data in parse((build/f"ntfs-{kind}.ntr").read_bytes()):
            f.seek(lba*512);f.write(data)
def verify(path):
    assert run(["ntfscat",path,"/HELLO.TXT"])==payload
    assert run(["ntfscat",path,"/ZTEST.TXT"])==b""
    assert run(["ntfscat",path,"/NINJALOG.BIN"])==seed()
    assert run(["ntfscat",path,"/NINJAAPP.BIN"])==seed(b"NINJAA01")
    names=run(["ntfsls","-a",path]).decode()
    assert "HELLO.TXT" in names and "ZTEST.TXT" in names,names
    for name in ("HELLO.TXT","ZTEST.TXT"):
        print(run(["ntfsinfo","-F","/"+name,path]).decode())
    print(run(["ntfsfix","-n",path]).decode())
def u16(b,o):return struct.unpack_from("<H",b,o)[0]
def u32(b,o):return struct.unpack_from("<I",b,o)[0]
def u64(b,o):return struct.unpack_from("<Q",b,o)[0]
def fixed(r):
    r=bytearray(r);at=u16(r,4);num=u16(r,6)
    for i in range(1,num):
        assert r[i*512-2:i*512]==r[at:at+2]
        r[i*512-2:i*512]=r[at+i*2:at+i*2+2]
    return r
def attr(r,kind):
    o=u16(r,20)
    while u32(r,o)!=0xffffffff:
        n=u32(r,o+4)
        if u32(r,o)==kind:return r[o:o+n]
        o+=n
    raise AssertionError("attribute absent")
def first_run(a):
    at=u16(a,32);h=a[at];nl=h&15;nd=h>>4
    assert nl and nd
    return int.from_bytes(a[at+1+nl:at+1+nl+nd],"little")*8
def locations(image,ids):
    mft=u64(image,48)*8;mirr=u64(image,56)*8
    rec=lambda n:fixed(image[(mft+n*2)*512:(mft+n*2+2)*512])
    bm=first_run(attr(rec(0),0xb0));ix=first_run(attr(rec(5),0xa0))
    allowed={mft+6,mft+7,mirr+6,mirr+7,bm,*range(ix,ix+8)}
    for n in ids:allowed.update((mft+n*2,mft+n*2+1))
    return allowed,mft
def diff_only(before,after,allowed):
    assert len(before)==len(after)
    for i in range(0,len(before),512):
        if i//512 not in allowed:assert before[i:i+512]==after[i:i+512],f"unexpected changed LBA {i//512}"
def dirty(image,mft):
    r=fixed(image[(mft+6)*512:(mft+8)*512]);a=attr(r,0x70)
    return bool(u16(a,u16(a,20)+10)&1)
def wait(q,log,markers,offset=0,seconds=45):
    deadline=time.monotonic()+seconds
    while time.monotonic()<deadline and q.poll() is None:
        s=log.read_text(errors="replace") if log.exists() else ""
        if "NINJA-OS CRASH REPORT" in s:raise RuntimeError("unexpected kernel crash")
        if all(m in s[offset:] for m in markers):return s
        time.sleep(.12)
    raise RuntimeError(f"missing {markers}; see {log}")
def call(io,cmd,args=None):
    msg={"execute":cmd}
    if args is not None:msg["arguments"]=args
    io.write(json.dumps(msg).encode()+b"\n");io.flush()
    while True:
        line=io.readline()
        if not line:raise RuntimeError("QMP disconnected")
        res=json.loads(line)
        if "error" in res:raise RuntimeError(str(res["error"]))
        if "return" in res:return
def send(io,word):
    keys={" ":"spc",".":"dot","-":"minus","/":"slash"}
    for key in [*word,"ret"]:
        call(io,"send-key",{"keys":[{"type":"qcode","data":keys.get(key,key)}],"hold-time":50})
        time.sleep(.10)
def boot(path,stage):
    log=out/f"create-boot-{stage}.txt";sock=path.parent/f"create{stage}.sock"
    cmd=["qemu-system-x86_64","-machine","pc,accel=tcg","-cpu","SandyBridge,+hypervisor","-m","4096",
         "-smp","1","-display","none","-monitor","none","-serial","none","-no-reboot","-no-shutdown",
         "-boot","order=d","-cdrom",str(build/"Ninja-OS-v0.23-dev.iso"),"-debugcon",f"file:{log}",
         "-global","isa-debugcon.iobase=0xe9","-qmp",f"unix:{sock},server=on,wait=off",
         "-device","ich9-ahci,id=sata","-drive",f"file={path},format=raw,if=none,id=createdisk,cache=writeback",
         "-device","ide-hd,drive=createdisk,bus=sata.0,serial=NINJA-CREATE-TEST"]
    with (out/f"create-qemu-{stage}.txt").open("wb") as err:
        q=subprocess.Popen(cmd,stdout=err,stderr=subprocess.STDOUT)
        try:
            wait(q,log,["NINJA-OS BOOT MILESTONE 17 REACHED","NINJA-OS SHELL READY"],seconds=150)
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(10);s.connect(str(sock))
                with s.makefile("rwb") as io:
                    assert "QMP" in json.loads(io.readline());call(io,"qmp_capabilities")
                    def command(word,markers):
                        off=len(log.read_text(errors="replace"));send(io,word)
                        return wait(q,log,markers,off)[off:]
                    if stage==1:
                        command("create deadbeef",["CREATE DENIED - NO WRITES"])
                        # Reserved system names are rejected before ordinary
                        # duplicate-file lookup, even on legacy volumes.
                        for reserved in ("ninjalog.bin","ninjaapp.bin"):
                            refused=command("mkfile 0 2 "+reserved+" wrong",
                                ["CREATE REFUSED - NO WRITES: RESERVED FILE NAME; NEVER CREATE OR OVERWRITE"])
                            assert "CREATE PREVIEW ONLY" not in refused,refused
                        text=command("mkfile 0 2 hello.txt "+payload.decode(),["CREATE PREVIEW ONLY - NO WRITES","TYPE WITHIN 120 SECONDS: CREATE ","OR TYPE CANCEL."])
                        match=re.search(r"CREATE ([0-9A-F]{8})",text);assert match
                        # Wrong token consumes pending operation, next correct token denied as well.
                        wrong="00000000" if match[1]!="00000000" else "00000001"
                        command("create "+wrong,["CREATE DENIED - NO WRITES"])
                        command("create "+match[1].lower(),["CREATE DENIED - NO WRITES"])
                        text=command("wincreate 0 2 hello.txt",["[OK] WIN32 WRITEFILE CAPTURED RAM CHECKSUM "+fnv(payload),"CREATE PREVIEW ONLY - NO WRITES","OR TYPE CANCEL."])
                        match=re.search(r"CREATE ([0-9A-F]{8})",text);assert match
                        wrong="00000000" if match[1]!="00000000" else "00000001"
                        command("create "+wrong,["CREATE DENIED - NO WRITES"])
                        command("dir 0 2",["DIRECTORY INDEX VALIDATED"])
                        text=command("wincreate 0 2 hello.txt",["[OK] WIN32 WRITEFILE CAPTURED RAM CHECKSUM "+fnv(payload),"CREATE PREVIEW ONLY - NO WRITES","OR TYPE CANCEL."])
                    elif stage==2:
                        command("dir 0 2",["FILE HELLO.TXT","DIRECTORY INDEX VALIDATED"])
                        command("cat 0 2 32",[payload.decode(),"FILE BYTES: 29"])
                        command("winread 0 2 hello.txt",["[OK] WIN32 NTFS READONLY SNAPSHOT RING 3 CHECKSUM "+fnv(payload),"WINREAD BYTES: 29"])
                        command("winread 0 2 nofile.txt",["WINREAD REFUSED"])
                        command("mkfile 0 2 hello.txt replacement",["CREATE REFUSED - NO WRITES","FILE EXISTS"])
                        text=command("mkfile 0 2 ztest.txt",["CREATE PREVIEW ONLY - NO WRITES","OR TYPE CANCEL."])
                    elif stage==3:
                        text=command("mkdir 0 2 docs",["CREATE PREVIEW ONLY - NO WRITES","OR TYPE CANCEL."])
                        match=re.search(r"CREATE ([0-9A-F]{8})",text);assert match
                        command("create "+match[1].lower(),["[OK] NTFS DIRECTORY CREATED AND VERIFIED"])
                        command("dir 0 2",["DIR DOCS"])
                        command("dir 0 2 34",["DIRECTORY INDEX VALIDATED; ENTRIES: 0"])
                        # QEMU's PS/2 input is paced; send a 512-byte payload.
                        text=command("mkfile 0 2 big.txt "+"a"*512,["CREATE PREVIEW ONLY - NO WRITES","BYTES 512","OR TYPE CANCEL."])
                    elif stage==4:
                        command("dir 0 2 docs",["DIRECTORY INDEX VALIDATED; ENTRIES: 0"])
                        text=command("mkfile 0 2 docs/note.txt nested",["CREATE PREVIEW ONLY - NO WRITES","OR TYPE CANCEL."])
                        match=re.search(r"CREATE ([0-9A-F]{8})",text);assert match
                        command("create "+match[1].lower(),["[OK] NTFS FILE CREATED AND VERIFIED"])
                        command("cat 0 2 docs/note.txt",["FILE BYTES: 6","nested"])
                        command("mkfile 0 2 docs/note.txt wrong",["CREATE REFUSED - NO WRITES","FILE EXISTS"])
                        text=command("mkdata 0 2 docs/large.bin 4096",["CREATE PREVIEW ONLY - NO WRITES","BYTES 4096","OR TYPE CANCEL."])
                    elif stage==6:
                        exe=(build/"windows-write-probe.exe").read_bytes()
                        command("winrun 0 2 run.exe",["[OK] WINDOWS PE32+ EXECUTED FROM NTFS DISK BYTES "+str(len(exe)),
                            "WINRUN OUTPUT CHECKSUM "+fnv(payload)])
                        command("winrun 0 2 bad.exe",["WINRUN REFUSED - TRUSTED PE EXECUTION NOT VERIFIED"])
                        command("winrun 0 2 missing.exe",["WINRUN REFUSED - NO COMPLETE EXECUTABLE"])
                        command("halt",["HALTING SAFELY."])
                        return
                    else:
                        command("dir 0 2 docs",["FILE LARGE.BIN","FILE NOTE.TXT","DIRECTORY INDEX VALIDATED; ENTRIES: 2"])
                        command("cat 0 2 docs/large.bin",["FILE BYTES: 4096","PREVIEW BYTES: 1024","PREVIEW TRUNCATED"])
                        command("cat 0 2 docs/note.txt",["FILE BYTES: 6","nested"])
                        command("winread 0 2 docs/note.txt",["[OK] WIN32 NTFS READONLY SNAPSHOT RING 3 CHECKSUM "+fnv(b"nested"),"WINREAD BYTES: 6"])
                        command("winread 0 2 docs/large.bin",["WINREAD REFUSED"])
                        command("halt",["HALTING SAFELY."])
                        return
                    match=re.search(r"CREATE ([0-9A-F]{8})",text);assert match
                    command("create "+match[1].lower(),["[OK] NTFS FILE CREATED AND VERIFIED"])
                    command("halt",["HALTING SAFELY."])
        finally:
            q.terminate()
            try:q.wait(timeout=5)
            except subprocess.TimeoutExpired:q.kill();q.wait()
            sock.unlink(missing_ok=True)
with tempfile.TemporaryDirectory(prefix="ninja-create-") as td:
    td=pathlib.Path(td);vol=td/"vol.raw"
    volume(vol,"small");before=vol.read_bytes()
    # A malformed reserved name must never become an exemption from the
    # ordinary-file checks. A legacy volume without the store still works.
    legacy=td/"legacy.raw"
    with legacy.open("wb") as f:f.truncate(GEOMETRIES["small"][1]*512)
    first=GEOMETRIES["small"][0]
    run(["mkntfs","-F","-Q","-L","NINJA-OS","-c","4096","-s","512","-p",first,"-H","255","-S","63",legacy])
    report=td/"report.bin";report.write_bytes(seed())
    run(["ntfscp","-f",legacy,report,"/NINJALOG.BIN"])
    print(run([build/"ntfs-create-test",legacy]).decode())
    assert run(["ntfscat",legacy,"/HELLO.TXT"])==payload
    assert run(["ntfscat",legacy,"/NINJALOG.BIN"])==seed()
    legacy.unlink()
    bad=td/"bad.raw";bad.write_bytes(before)
    short=td/"short.bin";short.write_bytes(b"not a reserved store")
    run(["ntfscp","-f",bad,short,"/NINJAAPP.BIN"])
    corrupted=bad.read_bytes()
    print(run([build/"ntfs-create-test",bad,"refuse-catalog"]).decode())
    assert bad.read_bytes()==corrupted
    bad.unlink()
    allowed,mft=locations(before,(32,33))
    # Validate on real mkntfs layouts, including exact Acer geometry.
    print(run([build/"ntfs-create-test",vol]).decode())
    verify(vol);expected=vol.read_bytes()
    diff_only(before,expected,allowed);assert not dirty(expected,mft)
    for mode in ("write","flush"):
        for i in range(1,8):
            vol.write_bytes(before)
            result=run([build/"ntfs-create-test",vol,i if mode=="write" else 0,i if mode=="flush" else 0])
            print(result.decode().strip())
            after=vol.read_bytes();diff_only(before,after,allowed)
            if mode=="write" and i==1:assert before==after
            elif not(mode=="flush" and i==7):assert dirty(after,mft)
    print("PASS: 14 write/flush failure paths and all untouched sectors")
    acer=td/"acer.raw";volume(acer,"acer")
    print(run([build/"ntfs-create-test",acer]).decode());verify(acer)
    acer.unlink()
    start,length=GEOMETRIES["small"];disk=td/"disk.raw"
    original=bytearray(b"\xa5")*((start+length+2048)*512)
    original[446:512]=bytes(66)
    struct.pack_into("<B3xB3xII",original,446,0x80,0x07,2048,2048)
    struct.pack_into("<B3xB3xII",original,462,0,0x07,start,length)
    original[510:512]=b"\x55\xaa";original[start*512:(start+length)*512]=before
    disk.write_bytes(original)
    boot(disk,1)
    first=disk.read_bytes()
    diff_only(original,first,{start+i for i in allowed})
    vol.write_bytes(first[start*512:(start+length)*512])
    assert run(["ntfscat",vol,"/HELLO.TXT"])==payload
    boot(disk,2)
    after=disk.read_bytes();original[start*512:(start+length)*512]=expected
    assert after==original,"guest and independently host-generated metadata images differ"
    vol.write_bytes(after[start*512:(start+length)*512]);verify(vol)
    print("PASS: native files persisted across QEMU reboot, match host creation byte-for-byte, no changes outside verified metadata")

    # Extended creation, after the original v0.9 regression image is verified.
    print(run([build/"ntfs-create-test",vol,"extended"]).decode())
    assert run(["ntfscat",vol,"/BIG.TXT"])==b"a"*512
    assert "DOCS" in run(["ntfsls","-a",vol]).decode()
    print(run(["ntfsinfo","-F","/DOCS",vol]).decode())
    # NTFS tools may synthesize "." and ".." even for a genuinely empty index.
    # Do not accept any actual child name, and retain the exact tool output.
    listing=run(["ntfsls","-a","-q","-p","/DOCS",vol]).decode()
    print("External empty directory listing:",repr(listing))
    assert all(line.strip() in ("",".","..","/DOCS:") for line in listing.splitlines()),listing
    verify(vol)
    extended=vol.read_bytes()
    extended_allowed,_=locations(before,(32,33,34,35))
    diff_only(before,extended,extended_allowed)
    assert not dirty(extended,mft)
    boot(disk,3)
    original[start*512:(start+length)*512]=extended
    assert disk.read_bytes()==original,"extended guest metadata differs from host"
    print("PASS: empty directory and 512-byte resident file validated by independent NTFS tools and QEMU")


    # One-level child directory insertion and bounded nonresident data.
    print(run([build/"ntfs-create-test",vol,"v11"]).decode())
    full=vol.read_bytes()
    assert run(["ntfscat",vol,"/DOCS/NOTE.TXT"])==b"nested"
    pattern=bytes(65+i%26 for i in range(4096))
    assert run(["ntfscat",vol,"/DOCS/LARGE.BIN"])==pattern
    names=run(["ntfsls","-a","-p","/DOCS",vol]).decode()
    assert "NOTE.TXT" in names and "LARGE.BIN" in names,names
    print(run(["ntfsinfo","-F","/DOCS/LARGE.BIN",vol]).decode())
    print(run(["ntfsfix","-n",vol]).decode())
    rec=lambda image,n:fixed(image[(mft+n*2)*512:(mft+n*2+2)*512])
    data_lba=first_run(attr(rec(full,37),0x80))
    vb=first_run(attr(rec(full,6),0x80))+(data_lba//8)//4096
    child_allowed={mft+6,mft+7,u64(before,56)*8+6,u64(before,56)*8+7,
                   first_run(attr(rec(before,0),0xb0)),mft+68,mft+69,
                   mft+72,mft+73,mft+74,mft+75,vb,*range(data_lba,data_lba+8)}
    diff_only(extended,full,child_allowed)
    assert not dirty(full,mft)
    boot(disk,4)
    original[start*512:(start+length)*512]=full
    assert disk.read_bytes()==original,"nested guest differs from independent host result"
    boot(disk,5)
    assert disk.read_bytes()==original,"read-only reboot changed disk"
    print("PASS: nested and nonresident files persisted after full reboot, external reader confirmed all 4096 bytes")

    # Independently exercise every nonresident write/flush interruption on
    # the prior image. Determine exact permitted ranges from a successful run.
    vol.write_bytes(extended)
    print(run([build/"ntfs-create-test",vol,"large-fault",0,0]).decode())
    fault_good=vol.read_bytes()
    flba=first_run(attr(rec(fault_good,36),0x80))
    fbitmap=first_run(attr(rec(fault_good,6),0x80))+(flba//8)//4096
    fault_allowed={mft+6,mft+7,u64(before,56)*8+6,u64(before,56)*8+7,
                   first_run(attr(rec(before,0),0xb0)),mft+68,mft+69,
                   mft+72,mft+73,fbitmap,*range(flba,flba+8)}
    assert run(["ntfscat",vol,"/DOCS/LARGE.BIN"])==pattern
    diff_only(extended,fault_good,fault_allowed);assert not dirty(fault_good,mft)
    for mode in ("write","flush"):
        for i in range(1,10):
            vol.write_bytes(extended)
            print(run([build/"ntfs-create-test",vol,"large-fault",i if mode=="write" else 0,i if mode=="flush" else 0]).decode())
            after=vol.read_bytes();diff_only(extended,after,fault_allowed)
            if mode=="write" and i==1:assert after==extended
            elif not(mode=="flush" and i==9):assert dirty(after,mft)
    print("PASS: all 18 nonresident fault paths contained within approved extents")


    # Another disposable image, seeded by an independent NTFS writer.
    # PE is larger than a preview and includes actual linked imports.
    exevol=td/"exevol.raw";exevol.write_bytes(before)
    exe=build/"windows-write-probe.exe"
    run(["ntfscp","-f",exevol,exe,"/RUN.EXE"])
    changed=bytearray(exe.read_bytes());changed[-1]^=1
    badexe=td/"bad.exe";badexe.write_bytes(changed)
    run(["ntfscp","-f",exevol,badexe,"/BAD.EXE"])
    assert run(["ntfscat",exevol,"/RUN.EXE"])==exe.read_bytes()
    assert run(["ntfscat",exevol,"/BAD.EXE"])==changed
    exedisk=td/"exedisk.raw"
    exebefore=bytearray(original)
    exebefore[start*512:(start+length)*512]=exevol.read_bytes()
    exedisk.write_bytes(exebefore)
    boot(exedisk,6)
    assert exedisk.read_bytes()==exebefore,"PE launch changed read-only disk"
    print("PASS: real NTFS-resident PE executable loaded and run, altered PE refused, all disk sectors unchanged")
