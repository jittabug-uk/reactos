"""Exercise the actual kernel GUI under QEMU, not a hosted mock-up."""
import hashlib,json,pathlib,shutil,socket,subprocess,sys,tempfile,time
build=pathlib.Path(sys.argv[1]).resolve()
out=pathlib.Path(sys.argv[2]).resolve();out.mkdir(parents=True,exist_ok=True)
firmware=sys.argv[3];assert firmware in ("bios","uefi")
log=out/"desktop.txt"
def wait(q,markers,start=0,limit=120):
    deadline=time.monotonic()+limit
    while time.monotonic()<deadline and q.poll() is None:
        text=log.read_text(errors="replace") if log.exists() else ""
        if "NINJA-OS CRASH REPORT" in text:raise RuntimeError(text[-4000:])
        if all(m in text[start:] for m in markers):return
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
        if "return" in res:return res["return"]
def key(io,k):
    call(io,"send-key",{"keys":[{"type":"qcode","data":k}],"hold-time":70})
    time.sleep(.16)
def event(io,*events):
    call(io,"input-send-event",{"events":list(events)})
    time.sleep(.19)
def move(io,dx,dy):
    while dx or dy:
        x=max(-32,min(32,dx));y=max(-32,min(32,dy))
        event(io,{"type":"rel","data":{"axis":"x","value":x}},{"type":"rel","data":{"axis":"y","value":y}})
        dx-=x;dy-=y
def button(io,down):
    event(io,{"type":"btn","data":{"button":"left","down":down}})
def snap(io,name):
    time.sleep(.5)
    path=out/(name+".ppm")
    call(io,"screendump",{"filename":str(path)})
    with path.open("rb") as f:
        assert f.readline().strip()==b"P6"
        w,h=map(int,f.readline().split());assert f.readline().strip()==b"255"
        pixels=f.read();assert len(pixels)==w*h*3
    # Exclude the live clock from exact before/after cursor comparisons.
    stable=bytearray(pixels)
    for y in range(h-(36*h+399)//400,h):
        start=(y*w+max(0,w-(110*w+639)//640))*3
        stable[start:(y+1)*w*3]=bytes((y+1)*w*3-start)
    return w,h,hashlib.sha256(stable).hexdigest(),bytes(stable)
with tempfile.TemporaryDirectory(prefix="ninja-desktop-") as td:
    td=pathlib.Path(td);sock=td/"qmp.sock"
    cmd=["qemu-system-x86_64","-machine","pc,accel=tcg","-cpu","SandyBridge,+hypervisor",
         "-m","4096","-rtc","base=2026-12-27T12:00:00,clock=vm","-smp","1","-display","none","-monitor","none","-serial","none",
         "-no-reboot","-no-shutdown","-boot","order=d","-cdrom",str(build/"Ninja-OS-v0.15.iso"),
         "-debugcon",f"file:{log}","-global","isa-debugcon.iobase=0xe9",
         "-qmp",f"unix:{sock},server=on,wait=off"]
    if firmware=="uefi":
        pairs=[("OVMF_CODE_4M.fd","OVMF_VARS_4M.fd"),("OVMF_CODE.fd","OVMF_VARS.fd")]
        fw=next((tuple(pathlib.Path("/usr/share/OVMF")/x for x in p) for p in pairs
                 if all((pathlib.Path("/usr/share/OVMF")/x).is_file() for x in p)),None)
        assert fw,"OVMF not found"
        vars=td/"vars.fd";shutil.copyfile(fw[1],vars)
        cmd+=["-drive",f"if=pflash,format=raw,readonly=on,file={fw[0]}","-drive",f"if=pflash,format=raw,file={vars}"]
    with (out/"qemu-output.txt").open("wb") as err:
        q=subprocess.Popen(cmd,stdout=err,stderr=subprocess.STDOUT)
        try:
            wait(q,["NINJA-OS BOOT MILESTONE 15 REACHED","NINJA-OS SHELL READY"])
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(15);s.connect(str(sock))
                with s.makefile("rwb") as io:
                    assert "QMP" in json.loads(io.readline());call(io,"qmp_capabilities")
                    def command(keys,markers):
                        offset=len(log.read_text(errors="replace"))
                        for k in keys:key(io,k)
                        wait(q,markers,offset,40)
                    command([*"desktop","ret"],["NINJA-OS GRAPHICAL DESKTOP READY","[OK] DESKTOP PS/2 MOUSE READY","[OK] DESKTOP RTC CLOCK READY"])
                    base=snap(io,"01-wallpaper")
                    w,h=base[:2]
                    assert w>=640 and h>=400
                    # Pixel color at top-left matches the native desktop chrome.
                    assert base[3][:3]==bytes((0x13,0x18,0x20)),base[3][:3]
                    command(["f1"],["DESKTOP SYSTEM OPEN"])
                    system=snap(io,"02-system")
                    assert base[2]!=system[2]
                    command(["right"],["DESKTOP WINDOW MOVED"])
                    assert snap(io,"03-keyboard-move")[2]!=system[2]
                    command(["f5"],["DESKTOP WINDOW CLOSED"])
                    # GRUB requests 1024x768, but compute actual logical canvas
                    # for a firmware that supplies a different supported size.
                    if w>1024:h=h*1024//w;w=1024
                    if h>768:w=w*768//h;h=768
                    # Speed selection must work before exact-coordinate mouse tests.
                    command(["f3"],["DESKTOP APPEARANCE OPEN"])
                    command(["6"],["DESKTOP POINTER SPEED CHANGED"])
                    command(["4"],["DESKTOP POINTER SPEED CHANGED"])
                    command(["f5"],["DESKTOP WINDOW CLOSED"])
                    before=snap(io,"cursor-before")
                    move(io,12,9)
                    after=snap(io,"cursor-after")
                    aw,ah=before[:2]
                    changed_pixels=sum(before[3][i:i+3]!=after[3][i:i+3] for i in range(0,len(before[3]),3))
                    # Only the old/new cursor areas should be changed.
                    assert 0<changed_pixels<=2*((9*aw+w-1)//w+1)*((18*ah+h-1)//h+1),changed_pixels
                    move(io,-12,-9)
                    assert snap(io,"cursor-restored")[2]==before[2]
                    move(io,42-w//2,158-h//2)
                    offset=len(log.read_text(errors="replace"));button(io,True);button(io,False)
                    wait(q,["DESKTOP NOTES OPEN"],offset,40)
                    empty=snap(io,"04-notes-empty")
                    for k in "ninja":key(io,k)
                    assert snap(io,"05-notes-typed")[2]!=empty[2]
                    # Notes window position is still its initialization location.
                    nx=max(94,min(162,w-min(526,w-126)-8))
                    ny=max(42,min(103,h-min(342,h-100)-44))
                    move(io,nx+32-42,ny+14-158)
                    offset=len(log.read_text(errors="replace"));button(io,True);move(io,33,32);button(io,False)
                    wait(q,["DESKTOP WINDOW MOVED"],offset,40)
                    snap(io,"06-mouse-drag")
                    command(["f3"],["DESKTOP APPEARANCE OPEN"])
                    command(["2"],["DESKTOP WALLPAPER CHANGED"])
                    changed=snap(io,"07-steel")
                    assert changed[2]!=base[2]
                    command(["f5"],["DESKTOP WINDOW CLOSED"])
                    command(["f6"],["DESKTOP START MENU TOGGLED"])
                    snap(io,"08-start-menu")
                    command(["4"],["DESKTOP APP MANAGER OPEN"])
                    command(["i"],["[OK] DESKTOP DEMO APP INSTALLED IN RAM"])
                    snap(io,"09-app-manager")
                    command(["1"],["DESKTOP APP LAUNCHED"])
                    command(["spc"],["DESKTOP APP COUNTER INCREMENTED"])
                    snap(io,"10-installed-app")
                    command(["b"],[])
                    command(["r"],["DESKTOP SESSION APP REMOVED"])
                    command(["f5"],["DESKTOP WINDOW CLOSED"])
                    command(["esc"],["NINJA-OS DESKTOP CLOSED; DIAGNOSTIC SHELL","NINJA> "])
                    command([*"about","ret"],["NINJA-OS INDEPENDENT KERNEL V0.15"])
                    command([*"halt","ret"],["HALTING SAFELY"])
        finally:
            q.terminate()
            try:q.wait(timeout=10)
            except subprocess.TimeoutExpired:q.kill();q.wait()
    print(f"PASS: {firmware} native clock, Start menu, app package install/launch/remove, actual framebuffer captures, keyboard, PS/2 mouse, windows, dragging, notes, wallpaper and shell return")
