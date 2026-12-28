"""Save and recover a native app catalog across independent QEMU boots.
Uses only temporary regular files; compares every byte outside catalog file.
"""
import hashlib,json,pathlib,re,socket,struct,subprocess,sys,tempfile,time
from ntfs_recipe import parse,GEOMETRIES
from log_seed import latest,seed

build=pathlib.Path(sys.argv[1]).resolve()
out=pathlib.Path(sys.argv[2]).resolve();out.mkdir(parents=True,exist_ok=True)
iso=build/"Ninja-OS-v0.23-dev.iso"
start,length=GEOMETRIES["small"]
def wait(q,log,markers,seconds=40):
    limit=time.monotonic()+seconds
    while time.monotonic()<limit and q.poll() is None:
        s=log.read_text(errors="replace") if log.exists() else ""
        if "NINJA-OS CRASH REPORT" in s:raise RuntimeError("unexpected kernel crash")
        if all(x in s for x in markers):return s
        time.sleep(.15)
    raise RuntimeError("missing markers "+repr(markers)+"; see "+str(log))
def call(io,command,args=None):
    msg={"execute":command}
    if args is not None:msg["arguments"]=args
    io.write(json.dumps(msg).encode()+b"\n");io.flush()
    while True:
        line=io.readline()
        if not line:raise RuntimeError("QMP disconnected")
        result=json.loads(line)
        if "error" in result:raise RuntimeError(str(result["error"]))
        if "return" in result:return
def send(io,word):
    for key in [*word,"ret"]:
        call(io,"send-key",{"keys":[{"type":"qcode","data":{" ":"spc",".":"dot"}.get(key,key)}],"hold-time":50})
        time.sleep(.11)
def boot(path,stage):
    before=hashlib.sha256(path.read_bytes()).digest()
    log=out/f"app-boot-{stage}.txt"
    qlog=out/f"qemu-{stage}.txt"
    sock=path.parent/f"q{stage}.sock"
    args=["qemu-system-x86_64","-machine","pc,accel=tcg","-cpu","SandyBridge,+hypervisor",
          "-m","4096","-smp","1","-display","none","-monitor","none","-serial","none",
          "-no-reboot","-no-shutdown","-boot","order=d","-cdrom",str(iso),
          "-debugcon",f"file:{log}","-global","isa-debugcon.iobase=0xe9",
          "-qmp",f"unix:{sock},server=on,wait=off",
          "-device","ich9-ahci,id=sata","-drive",
          f"file={path},format=raw,if=none,id=appdisk,cache=writeback",
          "-device","ide-hd,drive=appdisk,bus=sata.0,serial=NINJA-APP-TEST"]
    with qlog.open("wb") as f:
        q=subprocess.Popen(args,stdout=f,stderr=subprocess.STDOUT)
        try:
            wait(q,log,["NINJA-OS BOOT MILESTONE 17 REACHED","NINJA-OS SHELL READY","NINJA> "],150)
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(10);s.connect(str(sock))
                with s.makefile("rwb") as io:
                    assert "QMP" in json.loads(io.readline())
                    call(io,"qmp_capabilities")

                    def command(text,markers):
                        offset=len(log.read_text(errors="replace"))
                        send(io,text)
                        end=time.monotonic()+60
                        while time.monotonic()<end and q.poll() is None:
                            tail=log.read_text(errors="replace")[offset:]
                            if "NINJA-OS CRASH REPORT" in tail:raise RuntimeError("unexpected crash")
                            if all(marker in tail for marker in markers) and tail.endswith("NINJA> "):return tail
                            time.sleep(.1)
                        raise RuntimeError(f"missing {markers}: {tail}")
                    def gui(key,*markers):
                        offset=len(log.read_text(errors="replace"))
                        call(io,"send-key",{"keys":[{"type":"qcode","data":key}],"hold-time":70})
                        time.sleep(.16)
                        end=time.monotonic()+60
                        while time.monotonic()<end and q.poll() is None:
                            tail=log.read_text(errors="replace")[offset:]
                            if "NINJA-OS CRASH REPORT" in tail:raise RuntimeError("unexpected crash")
                            if all(marker in tail for marker in markers):return tail
                            time.sleep(.1)
                        raise RuntimeError(f"missing GUI {markers}: {tail}")
                    def open_store():
                        # The shell command does not return until the desktop closes.
                        send(io,"desktop")
                        wait(q,log,["NINJA-OS GRAPHICAL DESKTOP READY"])
                        gui("f7","DESKTOP APP MANAGER OPEN")
                        gui("p","DESKTOP APP STORE: SELECT DATA PARTITION")
                        gui("p","DESKTOP APP STORE: SELECT DATA PARTITION")
                    def close_store():
                        gui("esc","NINJA-OS DESKTOP CLOSED; DIAGNOSTIC SHELL","NINJA> ")
                    if stage==1:
                        command("appload 0 2",["APP CATALOG LOADED; GENERATION: 0"])
                        command("appadd 0 2 sample.nap",["APP PACKAGE REGISTERED IN RAM: Sample Card"])
                    else:
                        open_store()
                        gui("l","APP CATALOG LOADED; GENERATION: 1","DESKTOP APP STORE: CATALOG LOADED; NO DISK WRITES.")
                        close_store()
                        command("apps",["1 Sample Card"])
                        command("appadd 0 2 second.nap",["APP PACKAGE REGISTERED IN RAM: Second Card"])
                    command("appconfirm deadbeef",["APP SAVE DENIED - NO WRITES"])
                    command("appsave 0 2",["APP SAVE PREVIEW ONLY - NO WRITES"])
                    command("cancel",["CANCELLED - NO WRITES"])
                    command("appconfirm deadbeef",["APP SAVE DENIED - NO WRITES"])
                    if stage==1:
                        open_store()
                        # Cycle back to the non-NTFS first partition and refuse.
                        for _ in range(3):gui("p","DESKTOP APP STORE: SELECT DATA PARTITION")
                        gui("s","DESKTOP APP STORE: STORE REFUSED")
                        gui("p","DESKTOP APP STORE: SELECT DATA PARTITION")
                        gui("s","APP SAVE PREVIEW ONLY - NO WRITES","DESKTOP APP STORE: SAVE PREVIEW READY")
                        gui("n","DESKTOP APP STORE: CANCELLED; NO WRITES.")
                        gui("s","APP SAVE PREVIEW ONLY - NO WRITES","DESKTOP APP STORE: SAVE PREVIEW READY")
                        gui("f4","DESKTOP APP STORE: CANCELLED; NO WRITES.")
                        assert hashlib.sha256(path.read_bytes()).digest()==before,"preview/cancel changed disk"
                        gui("s","APP SAVE PREVIEW ONLY - NO WRITES","DESKTOP APP STORE: SAVE PREVIEW READY")
                        call(io,"screendump",{"filename":str(out/"app-save-confirm.ppm")})
                        gui("y","APP CATALOG SAVED AND VERIFIED; GENERATION: 1","DESKTOP APP STORE: CATALOG SAVED AND VERIFIED.")
                        close_store()
                    else:
                        preview=command("appsave 0 2",["APP SAVE PREVIEW ONLY - NO WRITES","APPCONFIRM"])
                        token=re.search(r"APPCONFIRM ([0-9A-F]{8})",preview)
                        assert token,preview
                        command("appconfirm "+token[1].lower(),[f"APP CATALOG SAVED AND VERIFIED; GENERATION: {stage}","ONLY APP STORE FILE DATA WRITTEN"])
                    send(io,"halt")
                    wait(q,log,["HALTING SAFELY."])
        finally:
            q.terminate()
            try:q.wait(timeout=5)
            except subprocess.TimeoutExpired:q.kill();q.wait()
            sock.unlink(missing_ok=True)

def expected(stage):
    result=bytearray(b"NACAT001")
    for title,body in [(b"Sample Card",b"First data package."),(b"Second Card",b"Second data package.")][:stage]:
        result.extend(struct.pack("<BIBB",1,0,len(title),len(body))+title+body)
    result.extend(bytes((4-stage)*7))
    return bytes(result)

with tempfile.TemporaryDirectory(prefix="ninja-app-") as td:
    td=pathlib.Path(td);volume=td/"vol.raw";disk=td/"disk.raw"
    with volume.open("w+b") as f:
        f.truncate(length*512)
        for lba,data in parse((build/"ntfs-small.ntr").read_bytes()):
            f.seek(lba*512);f.write(data)
    appfile=td/"NINJAAPP.BIN";appfile.write_bytes(seed(b"NINJAA01"))
    for name,contents in (("SAMPLE.NAP",b"NINJAAPP1\nCARD\nSample Card\nFirst data package.\n"),
                          ("SECOND.NAP",b"NINJAAPP1\nCARD\nSecond Card\nSecond data package.\n")):
        p=td/name;p.write_bytes(contents)
        subprocess.run(["ntfscp","-f",str(volume),str(p),"/"+name],check=True)
    subprocess.run(["ntfscp","-f",str(volume),str(appfile),"/NINJAAPP.BIN"],check=True)
    result=subprocess.check_output([str(build/"ntfs-image-test"),str(volume),"apps"],text=True)
    print(result)
    match=re.search(r"APP FILE SECTOR (\d+) RECORD (\d+)",result);assert match
    location=int(match[1]);app_off=(start+location)*512
    orig=bytearray(b"\xa5")*((start+length+2048)*512)
    orig[446:512]=bytes(66)
    struct.pack_into("<B3xB3xII",orig,446,0x80,0x07,2048,2048)
    struct.pack_into("<B3xB3xII",orig,462,0,0x07,start,length)
    orig[510:512]=b"\x55\xaa"
    orig[start*512:(start+length)*512]=volume.read_bytes()
    disk.write_bytes(orig)
    first=None
    for stage in (1,2):
        boot(disk,stage)
        after=disk.read_bytes()
        assert after[:app_off]==orig[:app_off] and after[app_off+65536:]==orig[app_off+65536:], "outside catalog file changed"
        raw=after[app_off:app_off+65536]
        summary=latest(raw,b"NINJAA01")
        assert summary[0]==stage and summary[2]==0 and summary[4]==expected(stage),summary
        if stage==1:first=raw[32768:]
        else:assert raw[32768:]==first,"previous valid slot changed"
        volume.write_bytes(after[start*512:(start+length)*512])
        assert subprocess.check_output(["ntfscat",str(volume),"/NINJAAPP.BIN"])==raw
        assert subprocess.check_output(["ntfscat",str(volume),"/NINJALOG.BIN"])==seed()
        subprocess.run(["ntfsfix","-n",str(volume)],check=True)
        print(f"PASS: boot {stage} catalog generation {stage}; all other disk bytes unchanged")
    (out/"NINJAAPP-after.bin").write_bytes(raw)
    print("PASS: graphical save, cancelled/refused writes, graphical reload and shell save across full reboot; distinct crash report untouched")
