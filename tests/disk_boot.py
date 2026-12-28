"""Boot a disposable copy of the standalone SATA disk, without ISO or USB."""
import hashlib,json,pathlib,shutil,socket,subprocess,sys,tempfile,time

build=pathlib.Path(sys.argv[1]).resolve()
out=pathlib.Path(sys.argv[2]).resolve();out.mkdir(parents=True,exist_ok=True)
firmware=sys.argv[3]
assert firmware in ("bios","uefi")
log=out/"disk-boot.txt"

def digest(p):
    with p.open("rb") as f:return hashlib.file_digest(f,"sha256").hexdigest()

def wait(proc,markers,offset=0,seconds=150):
    end=time.monotonic()+seconds
    while time.monotonic()<end and proc.poll() is None:
        data=log.read_text(errors="replace") if log.exists() else ""
        if "NINJA-OS CRASH REPORT" in data:raise RuntimeError("unexpected kernel crash")
        if all(m in data[offset:] for m in markers):return
        time.sleep(.15)
    raise RuntimeError(f"missing {markers}\n{log.read_text(errors='replace') if log.exists() else 'no log'}")

def call(io,command,args=None):
    msg={"execute":command}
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
        call(io,"send-key",{"keys":[{"type":"qcode","data":{" ":"spc",".":"dot"}.get(key,key)}],"hold-time":50})
        time.sleep(.11)

with tempfile.TemporaryDirectory(prefix="ninja-diskboot-") as td:
    td=pathlib.Path(td);disk=td/"disk.raw";sock=td/"qmp.sock"
    shutil.copyfile(pathlib.Path(sys.argv[4]) if len(sys.argv)>4 else build/"Ninja-OS-v0.23-dev-virtual-disk.raw",disk)
    before=digest(disk)
    cmd=["qemu-system-x86_64","-machine","pc,accel=tcg","-cpu","SandyBridge,+hypervisor",
         "-m","4096","-smp","1","-display","none","-monitor","none","-serial","none",
         "-no-reboot","-no-shutdown","-debugcon",f"file:{log}",
         "-global","isa-debugcon.iobase=0xe9","-qmp",f"unix:{sock},server=on,wait=off",
         "-device","ich9-ahci,id=sata","-drive",f"file={disk},format=raw,if=none,id=osdisk,cache=writeback",
         "-device","ide-hd,drive=osdisk,bus=sata.0,serial=NINJA-DISK-TEST,bootindex=1"]
    if firmware=="uefi":
        pairs=[("OVMF_CODE_4M.fd","OVMF_VARS_4M.fd"),("OVMF_CODE.fd","OVMF_VARS.fd")]
        fw=next((tuple(pathlib.Path("/usr/share/OVMF")/x for x in p) for p in pairs
                 if all((pathlib.Path("/usr/share/OVMF")/x).is_file() for x in p)),None)
        assert fw,"OVMF not found"
        vars=td/"vars.fd";shutil.copyfile(fw[1],vars)
        cmd+=["-drive",f"if=pflash,format=raw,readonly=on,file={fw[0]}","-drive",f"if=pflash,format=raw,file={vars}"]
    (out/"qemu-command.txt").write_text(" ".join(cmd)+"\n")
    with (out/"qemu-output.txt").open("wb") as err:
        proc=subprocess.Popen(cmd,stdout=err,stderr=subprocess.STDOUT)
        try:
            wait(proc,["NINJA-OS BOOT MILESTONE 17 REACHED","BOOT SOURCE: INSTALLED DISK","NINJA-OS SHELL READY",
                       "FIRMWARE: UEFI" if firmware=="uefi" else "FIRMWARE: LEGACY OR UNSPECIFIED"])
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(10);s.connect(str(sock))
                with s.makefile("rwb") as io:
                    assert "QMP" in json.loads(io.readline());call(io,"qmp_capabilities")
                    def command(text,markers):
                        offset=len(log.read_text(errors="replace"));send(io,text);wait(proc,markers,offset,60)
                    command("install 0 2",["INSTALL PREVIEW ONLY","USAGE: INSTALL DISK 1"])
                    command("install 0 1",["[OK] NTFS DATA PARTITION 2 MFT AND ROOT VALIDATED",
                                           "[OK] INSTALL LAYOUT PREVIEW; NO DISK WRITES","INSTALL MEDIA REQUIRED"])
                    command("deploy 0 1 deadbeef",["DEPLOY DENIED - NO WRITES"])
                    command("dir 0 2",["FILE KEEP.TXT","FILE NINJALOG.BIN","DIRECTORY INDEX VALIDATED"])
                    command("cat 0 2 keep.txt",["NTFS data preserved across Ninja-OS disk boot"])
                    command("halt",["HALTING SAFELY"])
        finally:
            proc.terminate()
            try:proc.wait(timeout=10)
            except subprocess.TimeoutExpired:proc.kill();proc.wait()
    assert digest(disk)==before,"boot or preview changed disk bytes"
    (out/"result.txt").write_text(f"PASS: {firmware} hard drive boot with no ISO, NTFS retained, read-only installer preview; SHA256 {before}\n")
    print((out/"result.txt").read_text())
