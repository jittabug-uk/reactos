"""Run QEMU from the independent ISO and exercise its keyboard-driven shell."""
import argparse,json,pathlib,re,shutil,socket,subprocess,time

p=argparse.ArgumentParser()
p.add_argument("iso");p.add_argument("firmware",choices=["bios","uefi"])
p.add_argument("mode",choices=["normal","panic"]);p.add_argument("memory",type=int)
p.add_argument("output");p.add_argument("--cpu",default="qemu64")
a=p.parse_args()
out=pathlib.Path(a.output).resolve();out.mkdir(parents=True,exist_ok=True)
log=out/("NinjaOS-Crash.txt" if a.mode=="panic" else "NinjaOS-Boot.txt")
log.unlink(missing_ok=True)
# Keep the UNIX path short regardless of checkout directory.
sock=pathlib.Path("/tmp")/f"ninja-v02-{__import__('os').getpid()}.sock"
sock.unlink(missing_ok=True)
cmd=["qemu-system-x86_64","-machine","pc,accel=tcg","-cpu",a.cpu+",+hypervisor",
     "-m",str(a.memory),"-smp","1","-display","none","-monitor","none",
     "-serial","none","-no-reboot","-no-shutdown","-boot","order=d",
     "-cdrom",str(pathlib.Path(a.iso).resolve()),"-debugcon",f"file:{log}",
     "-global","isa-debugcon.iobase=0xe9","-qmp",f"unix:{sock},server=on,wait=off"]
if a.firmware=="uefi":
    targets=[(pathlib.Path("/usr/share/OVMF/OVMF_CODE_4M.fd"),pathlib.Path("/usr/share/OVMF/OVMF_VARS_4M.fd")),
             (pathlib.Path("/usr/share/OVMF/OVMF_CODE.fd"),pathlib.Path("/usr/share/OVMF/OVMF_VARS.fd"))]
    fw=next((pair for pair in targets if all(x.is_file() for x in pair)),None)
    if not fw:raise SystemExit("OVMF firmware files not found")
    vars=out/"OVMF_VARS.fd";shutil.copyfile(fw[1],vars)
    cmd+=["-drive",f"if=pflash,format=raw,readonly=on,file={fw[0]}","-drive",f"if=pflash,format=raw,file={vars}"]
common=["[OK] X86-64 LONG MODE","[OK] EXCEPTION HANDLERS INSTALLED","[OK] BOOT TAGS VALIDATED",
        "[OK] EARLY REPORT BUFFER READY",
        "FIRMWARE: UEFI" if a.firmware=="uefi" else "FIRMWARE: LEGACY OR UNSPECIFIED"]
if a.cpu=="SandyBridge": common+=["CPU VENDOR: GenuineIntel"]
def content():return log.read_text(errors="replace") if log.exists() else ""
def wait_markers(q,required,seconds):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        s=content()
        missing=[x for x in required if x not in s]
        if not missing:return s
        if a.mode=="normal" and "NINJA-OS CRASH REPORT" in s:raise RuntimeError("unexpected crash")
        if q.poll() is not None:break
        time.sleep(.2)
    raise RuntimeError("missing markers: "+repr([x for x in required if x not in content()]))
def qmp_call(io,command,args=None):
    obj={"execute":command}
    if args is not None:obj["arguments"]=args
    io.write(json.dumps(obj).encode()+b"\n");io.flush()
    while True:
        raw=io.readline()
        if not raw:raise RuntimeError("QMP connection closed")
        msg=json.loads(raw)
        if "error" in msg:raise RuntimeError(str(msg["error"]))
        if "return" in msg:return msg["return"]
def send_command(io,word):
    for key in [*word,"ret"]:
        qmp_call(io,"send-key",{"keys":[{"type":"qcode","data":key}],"hold-time":50})
        time.sleep(.12)
with (out/"qemu.log").open("wb") as qlog:
    q=subprocess.Popen(cmd,stdout=qlog,stderr=subprocess.STDOUT)
    try:
        if a.mode=="panic":
            wait_markers(q,common+["INTENTIONAL EXCEPTION TEST","===== NINJA-OS CRASH REPORT =====",
                       "CPU EXCEPTION: 6","RIP 0x","===== END NINJA-OS CRASH REPORT ====="],150)
        else:
            wait_markers(q,common+["[OK] PHYSICAL PAGE ALLOCATOR SELF TEST","[OK] VIRTUAL PAGE MAPPING SELF TEST",
                       "[OK] PS/2 KEYBOARD INITIALIZED","[OK] TIMER INTERRUPTS RECEIVED",
                       "NINJA-OS BOOT MILESTONE 2 REACHED","NINJA-OS SHELL READY","NINJA> "],150)
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(10);s.connect(str(sock))
                with s.makefile("rwb") as io:
                    hello=json.loads(io.readline())
                    if "QMP" not in hello:raise RuntimeError("invalid QMP greeting")
                    qmp_call(io,"qmp_capabilities")
                    send_command(io,"help")
                    wait_markers(q,["NINJA> help","COMMANDS: HELP MEM TICKS CPU ABOUT CLEAR HALT"],10)
                    send_command(io,"mem")
                    wait_markers(q,["NINJA> mem\nFREE MAPPED 4K PAGES: ","FREE MAPPED RAM MiB: "],10)
                    send_command(io,"ticks")
                    text=wait_markers(q,["NINJA> ticks","PIT TICKS: "],10)
                    send_command(io,"ticks")
                    end=time.monotonic()+10
                    counts=[]
                    while time.monotonic()<end:
                        counts=[int(x) for x in re.findall(r"PIT TICKS: (\d+)\n",content())]
                        if len(counts)>=2:break
                        time.sleep(.1)
                    if len(counts)<2 or counts[1]<=counts[0]:raise RuntimeError("PIT timer did not advance")
                    send_command(io,"halt")
                    wait_markers(q,["NINJA> halt","NO DISK WRITES. HALTING SAFELY."],10)
            if "NINJA-OS CRASH REPORT" in content():raise RuntimeError("unexpected crash")
        print(content());print(f"PASS: {a.firmware} {a.mode}, {a.cpu}, {a.memory} MiB RAM")
    except (RuntimeError,OSError,ValueError) as e:
        print(content());raise SystemExit(f"FAIL: {e}")
    finally:
        q.terminate()
        try:q.wait(timeout=5)
        except subprocess.TimeoutExpired:q.kill();q.wait()
        (out/"OVMF_VARS.fd").unlink(missing_ok=True);sock.unlink(missing_ok=True)
