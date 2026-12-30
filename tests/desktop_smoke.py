"""Exercise the actual kernel GUI under QEMU, not a hosted mock-up."""
import re
import hashlib,json,pathlib,shutil,socket,struct,subprocess,sys,tempfile,time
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
         "-no-reboot","-no-shutdown","-boot","order=d","-cdrom",str(build/"Ninja-OS-v0.23-dev.iso"),
         "-debugcon",f"file:{log}","-global","isa-debugcon.iobase=0xe9",
         "-qmp",f"unix:{sock},server=on,wait=off"]
    # Disposable real filesystems: SATA NTFS and directly connected USB EHCI
    # FAT32. Both source images must be byte-identical after all guest reads.
    storage_checks=[]
    sata_payload=b"".join(f"NINJA SATA LINE {i:02d}\n".encode() for i in range(32))
    sata_package=b"NINJAAPP1\nCARD\nSATA Card\nRead-only graphical import from NTFS.\n"
    usb_package=b"NINJAAPP1\nCOUNTER\nUSB Counter\nImported from FAT32.\n"
    usb_payload=b"NINJA USB FILE\n"
    def fnv(data):
        h=2166136261
        for x in data:h=((h^x)*16777619)&0xffffffff
        return f"{h:08X}"
    if firmware=="bios":
        nt=td/"ntfs.raw";sata=td/"sata.raw";usb=td/"usb.raw"
        with nt.open("wb") as f:f.truncate(64*1024*1024)
        subprocess.run(["mkntfs","-F","-Q","-s","512","-p","2048",str(nt)],check=True)
        f=td/"HELLO.TXT";f.write_bytes(sata_payload)
        subprocess.run(["ntfscp","-f",str(nt),str(f),"/HELLO.TXT"],check=True)
        package=td/"WELCOME.NAP";package.write_bytes(sata_package)
        subprocess.run(["ntfscp","-f",str(nt),str(package),"/WELCOME.NAP"],check=True)
        mbr=bytearray(512);struct.pack_into("<B3xB3xII",mbr,446,0,7,2048,131072)
        mbr[510:512]=b"\x55\xaa"
        with sata.open("wb") as f:
            f.write(mbr);f.seek(2048*512)
            with nt.open("rb") as src:shutil.copyfileobj(src,f)
        with usb.open("wb") as f:f.truncate(64*1024*1024)
        subprocess.run(["mkfs.fat","-F","32","-s","1",str(usb)],check=True)
        f=td/"USB.TXT";f.write_bytes(usb_payload)
        subprocess.run(["mcopy","-i",str(usb),str(f),"::USB.TXT"],check=True)
        package=td/"ZZAPP.NAP";package.write_bytes(usb_package)
        subprocess.run(["mcopy","-i",str(usb),str(package),"::ZZAPP.NAP"],check=True)
        storage_checks=[(p,hashlib.sha256(p.read_bytes()).hexdigest()) for p in (sata,usb)]
        cmd+=["-device","ich9-ahci,id=sata","-drive",f"file={sata},format=raw,if=none,id=satadisk",
              "-device","ide-hd,bus=sata.0,drive=satadisk","-device","usb-ehci,id=ehci",
              "-drive",f"file={usb},format=raw,if=none,id=stick",
              "-device","usb-storage,bus=ehci.0,drive=stick"]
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
            wait(q,["NINJA-OS BOOT MILESTONE 17 REACHED","NINJA-OS SHELL READY"])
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
                    # The top-left pixel is the independent classic wallpaper.
                    assert base[3][:3]==bytes((0x0f,0x0a,0x0b)),base[3][:3]
                    command(["f1"],["DESKTOP SYSTEM OPEN"])
                    system=snap(io,"02-system")
                    assert base[2]!=system[2]
                    command(["f9"],["DESKTOP WINDOW MINIMIZED"])
                    minimized=snap(io,"02a-minimized")
                    assert minimized[2]!=system[2]
                    command(["f1"],["DESKTOP SYSTEM OPEN"])
                    assert snap(io,"02b-restored")[2]==system[2]
                    command(["f10"],["DESKTOP WINDOW MAXIMIZED"])
                    maximized=snap(io,"02c-maximized")
                    assert maximized[2]!=system[2]
                    command(["f10"],["DESKTOP WINDOW RESTORED"])
                    assert snap(io,"02d-restored-size")[2]==system[2]
                    command(["d"],["DESKTOP DEVICE MANAGER PCI SNAPSHOT: "])
                    assert re.search(r"DESKTOP DEVICE MANAGER PCI SNAPSHOT: [1-9][0-9]*",log.read_text())
                    assert snap(io,"02e-device-manager")[2]!=system[2]
                    key(io,"down")
                    command(["o"],["DESKTOP SYSTEM OVERVIEW"])
                    command(["f11"],["DESKTOP ALL WINDOWS HIDDEN"])
                    assert snap(io,"02f-show-desktop")[2]!=system[2]
                    command(["f11"],["DESKTOP WINDOWS RESTORED"])
                    assert snap(io,"02g-show-desktop-restored")[2]==system[2]
                    command(["right"],["DESKTOP WINDOW MOVED"])
                    assert snap(io,"03-keyboard-move")[2]!=system[2]
                    command(["f5"],["DESKTOP WINDOW CLOSED"])
                    # Native browser: real PS/2 punctuation and offline/HTTPS refusal.
                    command(["f6","6"],["DESKTOP WEB BROWSER OPEN"])
                    home=snap(io,"03a-browser-home")
                    def browser_url(s):
                        for c in s:
                            if c==":":
                                call(io,"send-key",{"keys":[{"type":"qcode","data":"shift"},{"type":"qcode","data":"semicolon"}],"hold-time":70})
                                time.sleep(.16)
                            else:key(io,{"." :"dot","/":"slash"}.get(c,c))
                    browser_url("https://example.com/")
                    command(["ret"],["DESKTOP BROWSER HTTPS REFUSED"])
                    assert snap(io,"03b-browser-https-refused")[2]!=home[2]
                    for _ in "https://example.com/":key(io,"backspace")
                    browser_url("http://example.com/")
                    command(["ret"],["DESKTOP BROWSER OFFLINE"])
                    snap(io,"03c-browser-offline")
                    command(["f5"],["DESKTOP WINDOW CLOSED"])
                    # Offline Wi-Fi panel exposes real backend refusal, not fictional APs.
                    command(["f6","w"],["DESKTOP WIFI PANEL OPEN"])
                    snap(io,"03d-wifi-panel")
                    command(["ret"],["DESKTOP WIFI SCAN REFUSED: LIVE BACKEND NOT READY; NO RF OR DMA"])
                    snap(io,"03e-wifi-scan-refused")
                    # QEMU does not contain either supported physical endpoint.
                    # Never invoke automatic hardware preparation on another NIC.
                    assert "DESKTOP AUTOMATIC BCM57785 START" not in log.read_text()
                    assert "DESKTOP WIFI CALIBRATION PREPARATION" not in log.read_text()
                    assert "DESKTOP WIFI INACTIVE MAC RESET PREPARATION" not in log.read_text()
                    assert "DESKTOP WIFI INACTIVE INI AND BOARD PREPARATION" not in log.read_text()
                    command(["esc"],["DESKTOP WIFI PANEL CLOSED"])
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
                    # The live taskbar minimizes/restores the same Notes instance.
                    move(io,205-42,h-18-158)
                    offset=len(log.read_text(errors="replace"));button(io,True);button(io,False)
                    wait(q,["DESKTOP WINDOW MINIMIZED"],offset,40)
                    hidden=snap(io,"05a-notes-hidden")
                    offset=len(log.read_text(errors="replace"));button(io,True);button(io,False)
                    wait(q,["DESKTOP WINDOW RESTORED"],offset,40)
                    assert snap(io,"05b-notes-restored")[2]!=hidden[2]
                    move(io,42-205,158-(h-18))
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
                    if firmware=="bios":
                        command(["f8"],["DESKTOP STORAGE OPEN","DESKTOP STORAGE VIEW 0 ITEMS 1"])
                        snap(io,"11-sata-drive")
                        command(["ret"],["DESKTOP STORAGE VIEW 1 ITEMS 1"])
                        command(["ret"],["DESKTOP STORAGE VIEW 2 ITEMS 2"])
                        command(["ret"],[f"[OK] STORAGE FILE PREVIEW BYTES {len(sata_payload)} FNV1A32 {fnv(sata_payload)}"])
                        top=snap(io,"12-sata-file")
                        key(io,"down")
                        assert snap(io,"12a-sata-scroll")[2]!=top[2]
                        command(["i"],["DESKTOP PACKAGE IMPORT REFUSED"])
                        command(["b"],["DESKTOP STORAGE VIEW 2 ITEMS 2"])
                        key(io,"down")
                        command(["ret"],[f"[OK] STORAGE FILE PREVIEW BYTES {len(sata_package)} FNV1A32 {fnv(sata_package)}"])
                        command(["i"],["[OK] DESKTOP PACKAGE IMPORTED IN RAM: SATA Card"])
                        command(["1"],["DESKTOP APP LAUNCHED"])
                        snap(io,"12b-sata-app")
                        command(["b"],[])
                        command(["r"],["DESKTOP SESSION APP REMOVED"])
                        command(["f8"],["DESKTOP STORAGE OPEN"])
                        command(["b"],["DESKTOP STORAGE VIEW 2 ITEMS 2"])
                        command(["b"],["DESKTOP STORAGE VIEW 1 ITEMS 1"])
                        command(["b"],["DESKTOP STORAGE VIEW 0 ITEMS 1"])
                        command(["u"],["USB HIGH SPEED BOT STORAGE READY (READ ONLY)","DESKTOP STORAGE VIEW 0 ITEMS 2"])
                        snap(io,"13-usb-drive")
                        key(io,"down")
                        command(["ret"],["DESKTOP STORAGE VIEW 1 ITEMS 1"])
                        command(["ret"],["DESKTOP STORAGE VIEW 2 ITEMS 2"])
                        command(["ret"],[f"[OK] STORAGE FILE PREVIEW BYTES {len(usb_payload)} FNV1A32 {fnv(usb_payload)}"])
                        snap(io,"14-usb-file")
                        command(["b"],["DESKTOP STORAGE VIEW 2 ITEMS 2"])
                        key(io,"down")
                        command(["ret"],[f"[OK] STORAGE FILE PREVIEW BYTES {len(usb_package)} FNV1A32 {fnv(usb_package)}"])
                        command(["i"],["[OK] DESKTOP PACKAGE IMPORTED IN RAM: USB Counter"])
                        command(["1"],["DESKTOP APP LAUNCHED"])
                        command(["spc"],["DESKTOP APP COUNTER INCREMENTED"])
                        snap(io,"14a-usb-app")
                        command(["f5"],["DESKTOP WINDOW CLOSED"])
                    # Scale within the actual firmware framebuffer, not by changing its mode.
                    command(["f3"],["DESKTOP APPEARANCE OPEN"])
                    unscaled=snap(io,"15-scale-normal")
                    for scale,shortcut in ((125,"8"),(150,"9")):
                        sw,sh=w*100//scale,h*100//scale
                        if sw>=640 and sh>=400:
                            command([shortcut],[f"DESKTOP UI SCALE {scale}% CANVAS {sw}X{sh}"])
                            scaled=snap(io,f"15-scale-{scale}")
                            assert scaled[:2]==unscaled[:2] and scaled[2]!=unscaled[2]
                            command(["7"],[f"DESKTOP UI SCALE 100% CANVAS {w}X{h}"])
                        else:
                            command([shortcut],["DESKTOP UI SCALE UNAVAILABLE AT THIS FRAMEBUFFER SIZE"])
                    command(["f5"],["DESKTOP WINDOW CLOSED"])
                    command(["esc"],["NINJA-OS DESKTOP CLOSED; DIAGNOSTIC SHELL","NINJA> "])
                    if firmware=="bios":
                        command([*"usbread0","ret"],["[OK] USB DISK 0 LBA 0 READ: 512 BYTES"])
                    command([*"about","ret"],["NINJA-OS INDEPENDENT KERNEL V0.23-DEV"])
                    command([*"halt","ret"],["HALTING SAFELY"])
        finally:
            q.terminate()
            try:q.wait(timeout=10)
            except subprocess.TimeoutExpired:q.kill();q.wait()
    for path,expected in storage_checks:
        assert hashlib.sha256(path.read_bytes()).hexdigest()==expected,"Storage browser changed source image"
    if storage_checks:print("PASS: real SATA NTFS and EHCI USB FAT32 desktop scrollable file preview and native package import; source disks unchanged")
    print(f"PASS: {firmware} native clock, Start menu, app package install/launch/remove, actual framebuffer captures, minimize/maximize/restore, keyboard, PS/2 mouse, windows, dragging, notes, wallpaper and shell return")
