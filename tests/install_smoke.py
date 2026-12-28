"""Deploy from ISO to a disposable SATA image, validate every byte, boot without ISO."""
import hashlib,json,pathlib,re,shutil,socket,struct,subprocess,sys,tempfile,time
build=pathlib.Path(sys.argv[1]).resolve()
out=pathlib.Path(sys.argv[2]).resolve();out.mkdir(parents=True,exist_ok=True)
firmware=sys.argv[3];assert firmware in ("bios","uefi")
template=build/"Ninja-OS-v0.23-dev-virtual-disk.raw"
log=out/"deploy.txt"
FIRST=2048;END=206848
def wait(proc,markers,offset=0,seconds=150):
    end=time.monotonic()+seconds
    while time.monotonic()<end and proc.poll() is None:
        data=log.read_text(errors="replace") if log.exists() else ""
        if "NINJA-OS CRASH REPORT" in data:raise RuntimeError("unexpected kernel crash")
        if all(m in data[offset:] for m in markers):return data[offset:]
        time.sleep(.12)
    raise RuntimeError(f"missing {markers}\n{log.read_text(errors='replace') if log.exists() else 'no log'}")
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
    for key in [*word,"ret"]:
        call(io,"send-key",{"keys":[{"type":"qcode","data":{" ":"spc"}.get(key,key)}],"hold-time":50})
        time.sleep(.11)
def digest(path,offset=0):
    with path.open("rb") as f:
        f.seek(offset);return hashlib.file_digest(f,"sha256").hexdigest()
def copy_region(source,dest,offset,count):
    source.seek(offset);dest.seek(offset)
    while count:
        chunk=source.read(min(count,1024*1024));assert chunk
        dest.write(chunk);count-=len(chunk)
with tempfile.TemporaryDirectory(prefix="ninja-deploy-") as td:
    td=pathlib.Path(td);disk=td/"disk.raw";sock=td/"qmp.sock"
    shutil.copyfile(template,disk)
    p1=td/"old-boot.raw"
    with p1.open("xb") as f:f.truncate((END-FIRST)*512)
    subprocess.run(["mkntfs","-F","-Q","-L","OLD_BOOT","-s","512","-p",str(FIRST),str(p1)],check=True)
    with disk.open("r+b") as f:
        old=bytearray(f.read(512));old[:440]=b"\xa5"*440
        struct.pack_into("<I",old,440,0x51a7d15c);old[450]=7
        f.seek(0);f.write(old);f.write(b"\xa5"*((FIRST-1)*512))
        f.seek(FIRST*512)
        with p1.open("rb") as src:shutil.copyfileobj(src,f)
    before=digest(disk);preserved=digest(disk,END*512)
    cmd=["qemu-system-x86_64","-machine","pc,accel=tcg","-cpu","SandyBridge,+hypervisor",
         "-m","4096","-smp","1","-display","none","-monitor","none","-serial","none",
         "-no-reboot","-no-shutdown","-boot","order=d","-cdrom",str(build/"Ninja-OS-v0.23-dev.iso"),
         "-debugcon",f"file:{log}","-global","isa-debugcon.iobase=0xe9",
         "-qmp",f"unix:{sock},server=on,wait=off","-device","ich9-ahci,id=sata",
         "-drive",f"file={disk},format=raw,if=none,id=osdisk,cache=writeback",
         "-device","ide-hd,drive=osdisk,bus=sata.0,serial=NINJA-DEPLOY-TEST"]
    with (out/"deploy-qemu.txt").open("wb") as err:
        q=subprocess.Popen(cmd,stdout=err,stderr=subprocess.STDOUT)
        try:
            wait(q,["NINJA-OS BOOT MILESTONE 17 REACHED","[OK] BOOT INSTALL RECIPE VALIDATED","NINJA-OS SHELL READY"])
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(10);s.connect(str(sock))
                with s.makefile("rwb") as io:
                    assert "QMP" in json.loads(io.readline());call(io,"qmp_capabilities")
                    def command(word,markers,seconds=60):
                        offset=len(log.read_text(errors="replace"));send(io,word)
                        return wait(q,markers,offset,seconds)
                    def preview():
                        txt=command("install 0 1",["[OK] INSTALL LAYOUT PREVIEW; NO DISK WRITES","OR TYPE CANCEL."])
                        match=re.search(r"DEPLOY 0 1 ([0-9A-F]{8})",txt);assert match,txt
                        return match[1].lower()
                    command("install 0 2",["USAGE: INSTALL DISK 1"])
                    command("deploy 0 1 deadbeef",["DEPLOY DENIED - NO WRITES"])
                    token=preview()
                    wrong="00000000" if token!="00000000" else "00000001"
                    command("deploy 0 1 "+wrong,["DEPLOY DENIED - NO WRITES"])
                    command("deploy 0 1 "+token,["DEPLOY DENIED - NO WRITES"])
                    token=preview()
                    command("cancel",["FORMAT CANCELLED - NO WRITES"])
                    command("deploy 0 1 "+token,["DEPLOY DENIED - NO WRITES"])
                    token=preview()
                    assert before==digest(disk),"preview or rejected deploy changed disk"
                    command("deploy 0 1 "+token,["[OK] NINJA-OS SSD INSTALL VERIFIED"],300)
                    command("halt",["HALTING SAFELY"])
        finally:
            q.terminate()
            try:q.wait(timeout=10)
            except subprocess.TimeoutExpired:q.kill();q.wait()
    with disk.open("rb") as f,template.open("rb") as src:
        new=f.read(512);expected=old[:];expected[:440]=src.read(512)[:440]
        expected[446]=0x80;expected[450]=0xef
        assert new==expected,"unexpected MBR changes"
        remaining=(END-1)*512
        while remaining:
            count=min(1024*1024,remaining)
            assert f.read(count)==src.read(count),"installed boot prefix differs"
            remaining-=count
    assert digest(disk,END*512)==preserved,"NTFS partition or tail altered"
    subprocess.run([sys.executable,str(pathlib.Path(__file__).with_name("disk_boot.py")),str(build),str(out/"reboot"),firmware,str(disk)],check=True)
    (out/"result.txt").write_text(f"PASS: token guards; boot prefix exact; original MBR disk identity and NTFS suffix preserved; {firmware} boot from installed SSD image without ISO; suffix SHA256 {preserved}\n")
    print((out/"result.txt").read_text())
