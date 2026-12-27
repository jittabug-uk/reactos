"""QEMU tests use only the independent kernel and export virtual debugcon logs."""
import argparse,pathlib,shutil,subprocess,time

p=argparse.ArgumentParser()
p.add_argument("iso")
p.add_argument("firmware",choices=["bios","uefi"])
p.add_argument("mode",choices=["normal","panic"])
p.add_argument("memory",type=int)
p.add_argument("output")
a=p.parse_args()
out=pathlib.Path(a.output).resolve()
out.mkdir(parents=True,exist_ok=True)
log=out/"NinjaOS-Crash.txt" if a.mode=="panic" else out/"NinjaOS-Boot.txt"
log.unlink(missing_ok=True)
cmd=["qemu-system-x86_64","-machine","pc,accel=tcg","-cpu","qemu64,+hypervisor",
     "-m",str(a.memory),"-smp","1","-display","none","-monitor","none",
     "-serial","none","-no-reboot","-no-shutdown","-boot","order=d",
     "-cdrom",str(pathlib.Path(a.iso).resolve()),"-debugcon",f"file:{log}",
     "-global","isa-debugcon.iobase=0xe9"]
if a.firmware=="uefi":
    targets=[(pathlib.Path("/usr/share/OVMF/OVMF_CODE_4M.fd"),pathlib.Path("/usr/share/OVMF/OVMF_VARS_4M.fd")),
             (pathlib.Path("/usr/share/OVMF/OVMF_CODE.fd"),pathlib.Path("/usr/share/OVMF/OVMF_VARS.fd"))]
    fw=next((pair for pair in targets if all(x.is_file() for x in pair)),None)
    if not fw:raise SystemExit("OVMF firmware files not found")
    vars=out/"OVMF_VARS.fd"
    shutil.copyfile(fw[1],vars)
    cmd+=["-drive",f"if=pflash,format=raw,readonly=on,file={fw[0]}","-drive",f"if=pflash,format=raw,file={vars}"]
required=["[OK] X86-64 LONG MODE","[OK] EXCEPTION HANDLERS INSTALLED","[OK] BOOT TAGS VALIDATED",
          "[OK] EARLY REPORT BUFFER READY", "FIRMWARE: UEFI" if a.firmware=="uefi" else "FIRMWARE: LEGACY OR UNSPECIFIED"]
if a.mode=="normal":required+=["NINJA-OS BOOT MILESTONE 1 REACHED"]
else:required+=["INTENTIONAL EXCEPTION TEST","===== NINJA-OS CRASH REPORT =====","CPU EXCEPTION: 6","RIP 0x","===== END NINJA-OS CRASH REPORT ====="]
with (out/"qemu.log").open("wb") as qlog:
    q=subprocess.Popen(cmd,stdout=qlog,stderr=subprocess.STDOUT)
    try:
        end=time.monotonic()+150
        logdata=""
        while time.monotonic()<end:
            if log.exists():logdata=log.read_text(errors="replace")
            if all(x in logdata for x in required):break
            if q.poll() is not None:break
            time.sleep(.25)
        missing=[x for x in required if x not in logdata]
        print(logdata)
        if missing:raise SystemExit("FAIL: missing markers: "+repr(missing))
        if a.mode=="normal" and "NINJA-OS CRASH REPORT" in logdata:raise SystemExit("FAIL: unexpected exception")
        print(f"PASS: {a.firmware} {a.mode}, {a.memory} MiB RAM")
    finally:
        q.terminate()
        try:q.wait(timeout=5)
        except subprocess.TimeoutExpired:q.kill();q.wait()
        (out/"OVMF_VARS.fd").unlink(missing_ok=True)
