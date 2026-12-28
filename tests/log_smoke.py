"""Write and recover a report across two independent QEMU boots.
Uses only temporary regular files; compares every byte outside report file.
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
        call(io,"send-key",{"keys":[{"type":"qcode","data":"spc" if key==" " else key}],"hold-time":50})
        time.sleep(.11)
def boot(path,stage):
    log=out/f"report-boot-{stage}.txt"
    qlog=out/f"qemu-{stage}.txt"
    sock=path.parent/f"q{stage}.sock"
    args=["qemu-system-x86_64","-machine","pc,accel=tcg","-cpu","SandyBridge,+hypervisor",
          "-m","4096","-smp","1","-display","none","-monitor","none","-serial","none",
          "-no-reboot","-no-shutdown","-boot","order=d","-cdrom",str(iso),
          "-debugcon",f"file:{log}","-global","isa-debugcon.iobase=0xe9",
          "-qmp",f"unix:{sock},server=on,wait=off",
          "-device","ich9-ahci,id=sata","-drive",
          f"file={path},format=raw,if=none,id=reportdisk,cache=writeback",
          "-device","ide-hd,drive=reportdisk,bus=sata.0,serial=NINJA-LOG-TEST"]
    with qlog.open("wb") as f:
        q=subprocess.Popen(args,stdout=f,stderr=subprocess.STDOUT)
        try:
            wait(q,log,["NINJA-OS BOOT MILESTONE 17 REACHED","NINJA-OS SHELL READY","NINJA> "],150)
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(10);s.connect(str(sock))
                with s.makefile("rwb") as io:
                    assert "QMP" in json.loads(io.readline())
                    call(io,"qmp_capabilities")
                    send(io,"loginfo 0 2")
                    wait(q,log,["[OK] NTFS REPORT FILE VALIDATED",f"REPORT GENERATION: {stage-1}"])
                    if stage==2:
                        send(io,"showlog 0 2")
                        wait(q,log,["===== SAVED REPORT TAIL =====","===== END SAVED REPORT TAIL ====="])
                    send(io,"savelog 0 2")
                    result=wait(q,log,["[OK] NTFS REPORT FILE SAVED AND VERIFIED",f"REPORT GENERATION: {stage}","ONLY REPORT FILE DATA WRITTEN"])
                    # Parse the generation/size/CRC from SAVELOG, not prior LOGINFO.
                    tail=result.split("[OK] NTFS REPORT FILE SAVED AND VERIFIED")[-1]
                    match=re.search(r"REPORT GENERATION: (\d+)\nREPORT BYTES: (\d+)\nREPORT DROPPED BYTES: (\d+)\nREPORT CRC32: ([0-9A-F]{8})",tail)
                    assert match,tail
                    send(io,"halt")
                    wait(q,log,["HALTING SAFELY."])
                    return (int(match[1]),int(match[2]),int(match[3]),int(match[4],16))
        finally:
            q.terminate()
            try:q.wait(timeout=5)
            except subprocess.TimeoutExpired:q.kill();q.wait()
            sock.unlink(missing_ok=True)
with tempfile.TemporaryDirectory(prefix="ninja-log-") as td:
    td=pathlib.Path(td);volume=td/"vol.raw";disk=td/"disk.raw"
    with volume.open("w+b") as f:
        f.truncate(length*512)
        for lba,data in parse((build/"ntfs-small.ntr").read_bytes()):
            f.seek(lba*512);f.write(data)
    result=subprocess.check_output([str(build/"ntfs-image-test"),str(volume),"report"],text=True)
    print(result)
    match=re.search(r"REPORT FILE SECTOR (\d+) RECORD (\d+)",result);assert match
    loc=int(match[1]);report_off=(start+loc)*512
    assert subprocess.check_output(["ntfscat",str(volume),"/NINJALOG.BIN"])==seed()
    # Build the full disk with an active guard partition and a trailing sentinel.
    orig=bytearray(b"\xa5")*((start+length+2048)*512)
    orig[446:512]=bytes(66)
    struct.pack_into("<B3xB3xII",orig,446,0x80,0x07,2048,2048)
    struct.pack_into("<B3xB3xII",orig,462,0,0x07,start,length)
    orig[510:512]=b"\x55\xaa"
    orig[start*512:(start+length)*512]=volume.read_bytes()
    disk.write_bytes(orig)
    saved_first=None
    for stage in (1,2):
        expected=boot(disk,stage)
        after=disk.read_bytes()
        assert after[:report_off]==orig[:report_off] and after[report_off+65536:]==orig[report_off+65536:], "outside report file changed"
        raw=after[report_off:report_off+65536]
        summary=latest(raw);assert summary[:4]==expected and summary[0]==stage and summary[1]>0
        assert b"NINJA-OS INDEPENDENT KERNEL V0.23-DEV" in summary[4]
        if stage==1:saved_first=raw[32768:]
        else:assert raw[32768:]==saved_first,"previous valid slot changed"
        volume.write_bytes(after[start*512:(start+length)*512])
        assert subprocess.check_output(["ntfscat",str(volume),"/NINJALOG.BIN"])==raw
        subprocess.run(["ntfsfix","-n",str(volume)],check=True)
        print(f"PASS: boot {stage} report generation {summary[0]}, bytes {summary[1]}, CRC {summary[3]:08X}, all other disk bytes unchanged")
    (out/"NINJALOG-after.bin").write_bytes(raw)
    print("PASS: report survived independent reboot; generation 2 saved, generation 1 preserved, NTFS tools verified file")
