"""Run QEMU from the independent ISO and exercise its keyboard-driven shell."""
import argparse,hashlib,json,pathlib,re,shutil,socket,struct,subprocess,tempfile,time
from disk_fixture import mbr_image,gpt_image,fnv
from log_seed import seed
from ntfs_recipe import parse,checks,GEOMETRIES

p=argparse.ArgumentParser()
p.add_argument("iso");p.add_argument("firmware",choices=["bios","uefi"])
p.add_argument("mode",choices=["normal","panic"]);p.add_argument("memory",type=int)
p.add_argument("output");p.add_argument("--cpu",default="qemu64")
a=p.parse_args()
do_format=a.mode=="normal" and a.firmware=="bios" and a.cpu=="SandyBridge"
out=pathlib.Path(a.output).resolve();out.mkdir(parents=True,exist_ok=True)
log=out/("NinjaOS-Crash.txt" if a.mode=="panic" else "NinjaOS-Boot.txt")
log.unlink(missing_ok=True)
# Keep the UNIX path short regardless of checkout directory.
sock=pathlib.Path("/tmp")/f"ninja-v10-{__import__('os').getpid()}.sock"
sock.unlink(missing_ok=True)
cmd=["qemu-system-x86_64","-machine","pc,accel=tcg","-cpu",a.cpu+",+hypervisor",
     "-m",str(a.memory),"-smp","1","-display","none","-monitor","none",
     "-serial","none","-no-reboot","-no-shutdown","-boot","order=d",
     "-cdrom",str(pathlib.Path(a.iso).resolve()),"-debugcon",f"file:{log}",
     "-global","isa-debugcon.iobase=0xe9","-qmp",f"unix:{sock},server=on,wait=off"]
# A synthetic disk with a known first sector. QEMU writes, if any, are
# redirected into a disposable snapshot; the original must remain unchanged.
fixtures=[]
ide_data=mbr_image();sata_data=gpt_image()
def fixture(name,data):
    path=out/name
    path.write_bytes(data)
    fixtures.append((path,hashlib.sha256(path.read_bytes()).hexdigest()))
    return path
if a.mode=="normal":
    disk=fixture("ide-fixture.raw",ide_data)
    cmd+=["-drive",f"file={disk},format=raw,if=ide,index=0,snapshot=on"]
    if a.firmware=="bios":
        sata=fixture("ahci-fixture.raw",sata_data)
        cmd+=["-device","ich9-ahci,id=sata","-drive",
              f"file={sata},format=raw,if=none,id=satadisk,snapshot=on",
              "-device","ide-hd,drive=satadisk,bus=sata.0"]
# Use an isolated SLIRP backend for actual RTL8139 DMA/DHCP testing.
# restrict=on prevents guest access to the outside network or host services.
if a.mode=="normal" and a.firmware=="bios" and a.memory==1024:
    cmd+=["-netdev","user,id=ninjanet,restrict=on",
          "-device","rtl8139,netdev=ninjanet,id=ninjanic,mac=52:54:00:12:34:56",
          "-object",f"filter-dump,id=ninjacapture,netdev=ninjanet,file={out/'virtual-ethernet.pcap'},maxlen=1518"]
# Only this separately generated, disposable disk is writable. Its first
# partition is active (must be refused); the second is a real mkntfs volume.
if do_format:
    fmt_start,fmt_len=4096,131072
    ntfs=out/"ntfs-before.raw"
    with ntfs.open("wb") as f:f.truncate(fmt_len*512)
    subprocess.run(["mkntfs","-F","-Q","-L","NINJA_TEST","-s","512","-p",str(fmt_start),str(ntfs)],check=True)
    small_payload=b"NINJA-OS NTFS RESIDENT FILE\n"
    large_payload=(b"NINJA-OS NTFS NONRESIDENT FILE\n"*180)
    with tempfile.TemporaryDirectory() as td:
        for name,payload in (("NINJA.TXT",small_payload),("LARGE.TXT",large_payload),("SAMPLE.NAP",b"NINJAAPP1\nCARD\nSample Card\nImported from NTFS.\n")):
            src=pathlib.Path(td)/name;src.write_bytes(payload)
            subprocess.run(["ntfscp","-f",str(ntfs),str(src),"/"+name],check=True)
    fmt_before=bytearray(b"\xa5")*((fmt_start+fmt_len+2048)*512)
    fmt_before[446:512]=bytes(66)
    struct.pack_into("<B3xB3xII",fmt_before,446,0x80,0x07,2048,2048)
    struct.pack_into("<B3xB3xII",fmt_before,462,0,0x07,fmt_start,fmt_len)
    fmt_before[510:512]=b"\x55\xaa"
    fmt_before[fmt_start*512:(fmt_start+fmt_len)*512]=ntfs.read_bytes()
    ntfs.unlink()
    fmt_path=out/"format-fixture.raw";fmt_path.write_bytes(fmt_before)
    fmt_hash=hashlib.sha256(fmt_before).hexdigest()
    cmd+=["-drive",f"file={fmt_path},format=raw,if=none,id=formatdisk,cache=writeback",
          "-device","ide-hd,drive=formatdisk,bus=sata.1,serial=NINJA-FORMAT-TEST"]
    # A sparse exact-geometry surrogate for the Acer's disk. Only the
    # disposable host file is writable, never a user disk.
    big_tmp=tempfile.TemporaryDirectory(prefix="ninja-big-ntfs-")
    big_path=pathlib.Path(big_tmp.name)/"acer.raw"
    big_first,big_len=GEOMETRIES["acer"];big_disk_sectors=468862128
    big_mbr=bytearray(512)
    struct.pack_into("<B3xB3xII",big_mbr,446,0x80,0x07,2048,204800)
    struct.pack_into("<B3xB3xII",big_mbr,462,0,0x07,big_first,big_len)
    big_mbr[510:512]=b"\x55\xaa"
    with big_path.open("w+b") as f:
        f.truncate(big_disk_sectors*512);f.write(big_mbr)
        for pos in (2048,big_first-1,big_first,big_first+big_len-1,big_first+big_len,big_disk_sectors-1):
            f.seek(pos*512);f.write(b"\xa5"*512)
    def hash_region(path,off,n):
        h=hashlib.sha256()
        with path.open("rb") as f:
            f.seek(off)
            while n:
                b=f.read(min(n,1024*1024))
                if not b:raise RuntimeError("short guard read")
                h.update(b);n-=len(b)
        return h.hexdigest()
    big_prefix=hash_region(big_path,0,big_first*512)
    big_suffix=hash_region(big_path,(big_first+big_len)*512,(big_disk_sectors-big_first-big_len)*512)
    cmd+=["-drive",f"file={big_path},format=raw,if=none,id=bigdisk,cache=writeback",
          "-device","ide-hd,drive=bigdisk,bus=sata.2,serial=NINJA-ACER-TEST"]
if a.firmware=="uefi":
    targets=[(pathlib.Path("/usr/share/OVMF/OVMF_CODE_4M.fd"),pathlib.Path("/usr/share/OVMF/OVMF_VARS_4M.fd")),
             (pathlib.Path("/usr/share/OVMF/OVMF_CODE.fd"),pathlib.Path("/usr/share/OVMF/OVMF_VARS.fd"))]
    fw=next((pair for pair in targets if all(x.is_file() for x in pair)),None)
    if not fw:raise SystemExit("OVMF firmware files not found")
    vars=out/"OVMF_VARS.fd";shutil.copyfile(fw[1],vars)
    cmd+=["-drive",f"if=pflash,format=raw,readonly=on,file={fw[0]}","-drive",f"if=pflash,format=raw,file={vars}"]
common=["NINJA-OS INDEPENDENT KERNEL V0.23-DEV","[OK] X86-64 LONG MODE","[OK] EXCEPTION HANDLERS INSTALLED","[OK] BOOT TAGS VALIDATED",
        "[OK] EARLY REPORT BUFFER READY",
        "FIRMWARE: UEFI" if a.firmware=="uefi" else "FIRMWARE: LEGACY OR UNSPECIFIED"]
if a.cpu=="SandyBridge": common+=["CPU VENDOR: GenuineIntel"]
def preview_fnv(data):
    h=2166136261
    for b in data:h=((h^b)*16777619)&0xffffffff
    return h
def content():return log.read_text(errors="replace") if log.exists() else ""
def wait_markers(q,required,seconds,start=0):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        s=content()
        missing=[x for x in required if x not in s[start:]]
        if a.mode=="normal" and "NINJA-OS CRASH REPORT" in s:raise RuntimeError("unexpected crash")
        if not missing:return s
        # An explicit terminal DHCP failure cannot turn into a successful
        # lease in the same diagnostic invocation. Fail immediately while
        # preserving the same positive acceptance markers and PCAP artifact.
        if "[OK] RTL8139 DHCP LEASE: 10.0.2.15" in required and "[FAIL] RTL8139 DHCP NO LEASE" in s[start:]:
            raise RuntimeError("RTL8139 DHCP failed; see virtual-ethernet.pcap and boot log")
        if q.poll() is not None:break
        time.sleep(.2)
    raise RuntimeError("missing markers: "+repr([x for x in required if x not in content()[start:]]))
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
        if key==" ":key="spc"
        if key==".":key="dot"
        if key=="/":key="slash"
        qmp_call(io,"send-key",{"keys":[{"type":"qcode","data":key}],"hold-time":50})
        time.sleep(.12)
with (out/"qemu.log").open("wb") as qlog:
    q=subprocess.Popen(cmd,stdout=qlog,stderr=subprocess.STDOUT)
    try:
        if a.mode=="panic":
            wait_markers(q,common+["INTENTIONAL EXCEPTION TEST","===== NINJA-OS CRASH REPORT =====",
                       "CPU EXCEPTION: 6","RIP 0x","===== END NINJA-OS CRASH REPORT ====="],150)
        else:
            wait_markers(q,common+["[OK] PHYSICAL PAGE ALLOCATOR SELF TEST","[OK] VIRTUAL PAGE MAPPING SELF TEST","[OK] USER ELF RING 3 NATIVE CXX FILE THREAD AND HEAP SELF TEST",
                       "[OK] WINDOWS PE32+ RING 3 MS X64 RETURN 110",
                       "[OK] WINDOWS PE32+ DLL NAMED IMPORT RING 3 RETURN 110",
                       "[OK] WIN32 KERNEL32 GetCurrentProcessId RING 3 PID 1 AND 2",
                       "[OK] WIN32 MULTI IMPORT PID TID ExitProcess STATUS 514",
                       "[OK] WIN32 X64 GS TEB PEB PID TID STACK",
                       "[OK] WIN32 PEB MODULE LIST AND UTF16 PROCESS PARAMETERS",
                       "[OK] WIN32 TWO DLL IMPORTS NTDLL DYNAMIC EXPORT AND THREE MODULE PEB",
                       "[OK] WIN32 NTDLL DIR64 DLL RELOCATION AND ORDINAL IMPORT EXPORT",
                       "[OK] WIN32 NTDLL PROCESS ATTACH AND DETACH",
                       "[OK] WIN32 KERNEL32 TO NTDLL DEPENDENCY IAT CALL",
                       "[OK] WIN32 PE EXPORT FORWARDER STATIC AND DYNAMIC RX CALLS",
                       "[OK] WIN32 PE TLS TEMPLATE ZERO FILL INDEX AND PROCESS CALLBACKS",
                       "[OK] WIN32 DYNAMIC TLS ALLOC GET SET FREE TEB SLOTS",
                       "[OK] WIN32 PROCESS HEAP ALLOC REALLOC SIZE FREE",
                       "[OK] WIN32 CREATE THREAD WAIT EXIT CODE AND PRIVATE TEB TLS",
                       "[OK] WIN32 AUTO MANUAL RESET EVENT AND COOPERATIVE SIGNAL WAIT",
                       "[OK] WIN32 RESIDENT MODULE REFERENCE AND FILENAME APIS",
                       "[OK] WIN32 VirtualAlloc VirtualFree GetLastError RW NX ZERO REUSE",
                       "[OK] WIN32 CreateFileW WriteFile ReadFile CloseHandle PRIVATE RAM",
                       "[OK] WINDOWS PE32+ DIR64 RELOCATION RING 3 RETURN 110",
                       "[OK] WINDOWS SYS DriverEntry RING 3 NTSTATUS 0 AND UNLOAD POINTER",
                       "[OK] WINDOWS SYS IoCreateDevice IoDeleteDevice PRIVATE OBJECT CLEANUP",
                       "[OK] WINDOWS SYS IRP_MJ_CREATE DISPATCH COMPLETION AND UNLOAD",
                       "[OK] WINDOWS SYS IRP_MJ_DEVICE_CONTROL BUFFERED IOCTL COMPLETION",
                       "[OK] WINDOWS SYS TAGGED NONPAGED POOL ALLOC FREE",
                       "[OK] WINDOWS SYS NAMED DEVICE SYMBOLIC LINK LIFECYCLE",
                       "[OK] WINDOWS SYS IRP_MJ_CLOSE DISPATCH COMPLETION AND UNLOAD",
                       "[OK] PS/2 KEYBOARD INITIALIZED","[OK] TIMER INTERRUPTS RECEIVED",
                       "[OK] PCI HARDWARE ENUMERATED:","VERIFIED NTFS FORMAT RECIPES: 2",
                       "[OK] HIGH MEMORY ABOVE 4 GiB SELF TEST" if a.memory>=4096 else "NO USABLE RAM ABOVE 4 GiB",
                       "NINJA-OS SPLASH READY","NINJA-OS SPLASH COMPLETE","NINJA-OS BOOT MILESTONE 17 REACHED","NINJA-OS SHELL READY","NINJA> "],150)
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(10);s.connect(str(sock))
                with s.makefile("rwb") as io:
                    hello=json.loads(io.readline())
                    if "QMP" not in hello:raise RuntimeError("invalid QMP greeting")
                    qmp_call(io,"qmp_capabilities")
                    send_command(io,"help")
                    wait_markers(q,["NINJA> help","COMMANDS: HELP MEM TICKS CPU PCI DISKS READ0 IDE0 PARTS VOLUMES NTFS DIR CAT LOGINFO SAVELOG SHOWLOG MKFILE MKDIR MKDATA CREATE FORMAT INSTALL DEPLOY DESKTOP APPADD APPS APPSAVE APPLOAD APPCONFIRM USBSCAN USBREAD0 NETDEVICES NETTEST NETDHCP BCMINFO BCMLINK BCMDMA BCMNET IPCONFIG PING NETSTAT DNS TCPCONNECT HTTPGET HTTPREAD HTTPSGET TLSUTC UDPSEND NETDOWN WIFIINFO WIFIROM WIFISCAN WIFITX WIFIAUTH KEYMAP RNGINFO RNGSEED CANCEL ABOUT CLEAR HALT"],10)
                    # Seed entry is private, including cancellation and short-input refusal.
                    # Use only a public synthetic fixture in this disposable guest.
                    start=len(content())
                    send_command(io,"rnginfo")
                    wait_markers(q,["EXTERNAL ONE-TIME SEED: NOT READY","NO CLOCK OR NETWORK PRNG FALLBACK\nNINJA> "],10,start)
                    seed_cases=[("abcde12345","esc","NINJA> ",False),
                                ("badcafe123","ret","SEED REFUSED - NO CHANGE\nNINJA> ",False)]
                    if a.firmware=="bios" and a.memory==1024:
                        seed_cases.append((bytes(range(1,49)).hex(),"ret",
                            "EXTERNAL CSPRNG SEED ACCEPTED FOR THIS BOOT\nNINJA> ",True))
                    for keys,terminal,marker,ready in seed_cases:
                        start=len(content())
                        send_command(io,"rngseed")
                        prompt=wait_markers(q,["INPUT HIDDEN; ENTER SUBMITS, ESC CANCELS.\n"],10,start)
                        private_start=len(prompt)
                        # Let the input mode discard any pending command keystrokes.
                        time.sleep(.25)
                        for key in [*keys,terminal]:
                            qmp_call(io,"send-key",{"keys":[{"type":"qcode","data":key}],"hold-time":50})
                            time.sleep(.12)
                        result=wait_markers(q,[marker],10,private_start)
                        if result[private_start:]!=marker:raise RuntimeError("unexpected output during private seed entry")
                        start=len(content())
                        send_command(io,"rnginfo")
                        expected="READY" if ready else "NOT READY"
                        wait_markers(q,[f"EXTERNAL ONE-TIME SEED: {expected}\nNO CLOCK OR NETWORK PRNG FALLBACK\nNINJA> "],10,start)
                    # Exercise the guest's real PS/2 layout rather than only
                    # the host decoder. Harmless unknown command: no writes.
                    for layout,at_key,quote_key in (("uk","apostrophe","2"),("us","2","apostrophe")):
                        start=len(content())
                        send_command(io,"keymap "+layout)
                        expected="KEYBOARD: UK (SHIFT + APOSTROPHE FOR @)" if layout=="uk" else "KEYBOARD: US (SHIFT + 2 FOR @)"
                        wait_markers(q,[expected+"\nNINJA> "],10,start)
                        start=len(content())
                        for k in (at_key,quote_key,"1","4","5","6","7","8","9","0","semicolon","slash"):
                            qmp_call(io,"send-key",{"keys":[{"type":"qcode","data":"shift"},{"type":"qcode","data":k}],"hold-time":70})
                            time.sleep(.16)
                        qmp_call(io,"send-key",{"keys":[{"type":"qcode","data":"ret"}],"hold-time":50})
                        wait_markers(q,['@"!$%^&*():?\nUNKNOWN COMMAND. TYPE HELP.\nNINJA> '],10,start)
                    start=len(content())
                    send_command(io,"keymap uk")
                    wait_markers(q,["KEYBOARD: UK (SHIFT + APOSTROPHE FOR @)"],10,start)
                    start=len(content())
                    send_command(io,"keymap us extra")
                    wait_markers(q,["USAGE: KEYMAP UK OR KEYMAP US\nNINJA> "],10,start)
                    start=len(content())
                    send_command(io,"keymap")
                    wait_markers(q,["KEYBOARD: UK (SHIFT + APOSTROPHE FOR @)\nNINJA> "],10,start)
                    # The QEMU machine has no matching Acer Broadcom controller.
                    # Explicit probe must refuse rather than touch another NIC.
                    start=len(content())
                    send_command(io,"bcminfo")
                    wait_markers(q,["bcminfo\nBCMINFO REFUSED: NO SAFE BCM57785 MMIO MAPPING\nNINJA> "],10,start)
                    start=len(content())
                    send_command(io,"bcmlink")
                    wait_markers(q,["bcmlink\nBCMLINK FAILED: TARGET/BAR/POWER REFUSED\nPHY ID: 0x0000000000000000\nINITIAL BMCR: 0x0000000000000000\nLINK TEST ONLY; NO DMA OR DHCP. REBOOT BEFORE RETRY.\nNINJA> "],10,start)
                    start=len(content())
                    send_command(io,"bcmdma")
                    wait_markers(q,["bcmdma\nBCMDMA REFUSED: LINK INITIALIZATION REQUIRED OR REFUSED\nNO DMA ADDRESSES PUBLISHED; NO PACKETS SENT.\nNINJA> "],10,start)
                    start=len(content())
                    send_command(io,"bcmnet")
                    wait_markers(q,["bcmnet\nBCMNET BUILD 68: GUARDED RESET AND POLLING ETHERNET\nBCMNET REFUSED: LINK INITIALIZATION REFUSED\nNO ETHERNET SESSION STARTED\nNINJA> "],10,start)
                    start=len(content())
                    for cmd,marker in [("ipconfig","ETHERNET OFFLINE; USE BCMNET"),("netstat","ETHERNET OFFLINE; USE BCMNET"),("ping 1.1.1.1","ETHERNET OFFLINE; USE BCMNET"),("dns example.com","ETHERNET OFFLINE; USE BCMNET"),("tcpconnect 1.1.1.1 443","ETHERNET OFFLINE; USE BCMNET"),("httpget example.com /","ETHERNET OFFLINE; USE BCMNET"),("httpread","NO HTTP DOWNLOAD"),("httpsget example.com /","HTTPS REFUSED: CONFIRM UTC WITH TLSUTC"),("tlsutc 2026 2 30 0 0 0","UTC REFUSED; DATE INVALID OR TLS ACTIVE"),("udpsend 1.1.1.1 7 test","ETHERNET OFFLINE; USE BCMNET"),("wifiscan","WIFISCAN REFUSED: NO CACHED VALID CALIBRATION PLAN"),("wifitx gb 1","WIFITX REFUSED: NO COMPLETED ENABLED PHYSICAL SURVEY"),("wifitx us 1","USAGE: WIFITX GB AP-NUMBER (UK, OWN NETWORK ONLY)"),("wifiauth gb 1","WIFITX REFUSED: NO COMPLETED ENABLED PHYSICAL SURVEY"),("wifiauth us 1","USAGE: WIFIAUTH GB AP-NUMBER (UK, OWN NETWORK ONLY)"),("netdown","NO ACTIVE ETHERNET SESSION")]:
                        start=len(content())
                        send_command(io,cmd)
                        wait_markers(q,[cmd+"\n"+marker+"\nNINJA> "],10,start)
                    start=len(content())
                    send_command(io,"wifiinfo")
                    wait_markers(q,["wifiinfo\nWIFIINFO REFUSED: NO SAFE AR9287 MMIO MAPPING\nNINJA> "],10,start)
                    start=len(content())
                    send_command(io,"wifirom")
                    wait_markers(q,["wifirom\nWIFIROM REFUSED: NO SAFE AR9287 PCI DEVICE\nNINJA> "],10,start)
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
                    send_command(io,"pci")
                    wait_markers(q,["NINJA> pci","PCI DEVICES: "],15)
                    if a.firmware=="bios" and a.memory==1024:
                        send_command(io,"netdevices")
                        wait_markers(q,["NINJA> netdevices","NETWORK CONTROLLERS: ","HARDWARE NETWORK DRIVERS NOT ENABLED"],15)
                        send_command(io,"nettest")
                        wait_markers(q,["LWIP 2.2.0 (REACTOS 0.4.16 SOURCE) - ISOLATED ETHERNET TEST",
                            "[OK] ARP","[OK] ICMP","[OK] CORRUPT CHECKSUM REJECTED","[OK] UDP RECEIVE",
                            "[OK] DHCP DISCOVER FRAME","NO PHYSICAL NETWORK CONNECTION OR DISK WRITES"],20)
                        # The normal boot must not activate a NIC. Explicit test
                        # gets an address from QEMU's DHCP server, then stops DMA.
                        for attempt in range(2):
                            start=len(content())
                            send_command(io,"netdhcp")
                            wait_markers(q,["[OK] RTL8139 DHCP LEASE: 10.0.2.15",
                                "SUBNET: 255.255.255.0","GATEWAY: 0.0.0.0",
                                "[OK] RTL8139 DETACHED; DMA DISABLED",
                                "VIRTUAL NETWORK DIAGNOSTIC ONLY; NO DISK WRITES","NINJA> "],45,start)
                        # Link disconnected: bounded failure and safe shutdown.
                        qmp_call(io,"set_link",{"name":"ninjanic","up":False})
                        start=len(content())
                        send_command(io,"netdhcp")
                        wait_markers(q,["[FAIL] RTL8139 DHCP NO LEASE",
                            "[OK] RTL8139 DETACHED; DMA DISABLED","NINJA> "],45,start)
                        qmp_call(io,"set_link",{"name":"ninjanic","up":True})


                    send_command(io,"disks")
                    required=["NINJA> disks","IDE CONTROLLER","READABLE ATA DISKS: 1","ATA DISK 0"]
                    if a.firmware=="bios":required+=["AHCI CONTROLLER","AHCI SATA READS; GUARDED FORMAT","SATA LINK UP PORT 0","READABLE AHCI DISKS: 3" if do_format else "READABLE AHCI DISKS: 1","AHCI DISK 0 PORT 0"]
                    wait_markers(q,required,30)
                    send_command(io,"read0")
                    kind="AHCI" if a.firmware=="bios" else "ATA"
                    expected=fnv(sata_data if a.firmware=="bios" else ide_data)
                    wait_markers(q,["NINJA> read0",f"[OK] {kind} DISK 0 LBA 0 READ: 512 BYTES",
                                    f"FNV1A32 {expected:08X}","MBR SIGNATURE: 55AA"],45)
                    send_command(io,"parts")
                    marker="[OK] GPT PRIMARY TABLE CRC VERIFIED" if a.firmware=="bios" else "[OK] MBR PRIMARY TABLE VALIDATED"
                    wait_markers(q,["NINJA> parts",marker,"PART 1 START 64 SECTORS 128","PARTITION COUNT: 1"],60)
                    if a.firmware=="bios":
                        send_command(io,"ide0")
                        wait_markers(q,["NINJA> ide0","[OK] ATA DISK 0 LBA 0 READ: 512 BYTES",
                                        f"FNV1A32 {fnv(ide_data):08X}"],30)
                    if do_format:
                        send_command(io,"volumes 1")
                        wait_markers(q,["NINJA> volumes 1","NTFS BOOT SECTOR RECOGNIZED"],30)
                        start=len(content())
                        send_command(io,"ntfs 1 2")
                        wait_markers(q,["[OK] NTFS MFT AND ROOT RECORD VALIDATED","MFT RECORD BYTES: 1024","READ ONLY - NO DISK WRITES"],30,start)
                        start=len(content())
                        send_command(io,"dir 1 2")
                        listing=wait_markers(q,["FILE NINJA.TXT","FILE LARGE.TXT","[OK] DIRECTORY INDEX VALIDATED"],30,start)
                        listing_slice=listing[start:]
                        for name,payload in (("NINJA.TXT",small_payload),("LARGE.TXT",large_payload)):
                            match=re.search(r"MFT (\d+) FILE "+re.escape(name),listing_slice)
                            if not match:raise RuntimeError("missing directory record "+name)
                            start=len(content())
                            send_command(io,"cat 1 2 "+match.group(1))
                            expected=payload[:1024]
                            wait_markers(q,[f"FILE BYTES: {len(payload)}; PREVIEW BYTES: {len(expected)}",
                                f"PREVIEW FNV1A32 {preview_fnv(expected):08X}","===== END FILE PREVIEW ====="],30,start)
                        start=len(content())
                        send_command(io,"appadd 1 2 sample.nap")
                        wait_markers(q,["[OK] APP PACKAGE REGISTERED IN RAM: Sample Card"],30,start)
                        start=len(content())
                        send_command(io,"apps")
                        wait_markers(q,["SESSION APPS (RAM ONLY)","1 Sample Card"],10,start)
                        start=len(content())
                        send_command(io,"appadd 1 2 sample.nap")
                        wait_markers(q,["APP IMPORT REFUSED - INVALID, DUPLICATE OR FULL; NO WRITES"],30,start)
                        if hashlib.sha256(fmt_path.read_bytes()).hexdigest()!=fmt_hash:
                            raise RuntimeError("NTFS reader modified disk")
                        print("PASS: actual NTFS file previews, read-only package import, duplicate refusal and unchanged source disk")
                        send_command(io,"format ntfs 0 1")
                        wait_markers(q,["FORMAT REQUIRES A VALID MBR TABLE; NO WRITES"],20)
                        send_command(io,"format fat32 1 1")
                        wait_markers(q,["REFUSED: ONLY NON-ACTIVE PRIMARY DATA PARTITIONS"],20)
                        start=len(content())
                        send_command(io,"format fat32 1 2")
                        wait_markers(q,["FORMAT PREVIEW ONLY - NO WRITES","TYPE WITHIN 120 SECONDS: ERASE 1 2 "],30,start)
                        send_command(io,"cancel")
                        wait_markers(q,["FORMAT CANCELLED - NO WRITES"],10)
                        send_command(io,"erase 1 2 00000000")
                        wait_markers(q,["ERASE DENIED - NO WRITES"],10)
                        if hashlib.sha256(fmt_path.read_bytes()).hexdigest()!=fmt_hash:
                            raise RuntimeError("preview/cancel modified disk")
                        start=len(content())
                        send_command(io,"format fat32 1 2")
                        txt=wait_markers(q,["TYPE WITHIN 120 SECONDS: ERASE 1 2 ","OR TYPE CANCEL."],30,start)
                        match=re.search(r"ERASE 1 2 ([0-9A-F]{8})",txt[start:])
                        if not match:raise RuntimeError("format token not found")
                        send_command(io,"erase 1 2 "+match.group(1).lower())
                        wait_markers(q,["[OK] FAT32 QUICK FORMAT VERIFIED","PARTITION TYPE 0C"],120)
                        send_command(io,"volumes 1")
                        wait_markers(q,["FAT32 BOOT SECTOR RECOGNIZED"],30)
                        # Verify FAT before converting it back to NTFS.
                        final=fmt_path.read_bytes()
                        fmt_before[466]=0x0c
                        if final[:fmt_start*512]!=fmt_before[:fmt_start*512] or final[(fmt_start+fmt_len)*512:]!=fmt_before[(fmt_start+fmt_len)*512:]:
                            raise RuntimeError("FAT format modified adjacent bytes")
                        volume=out/"fat32-after.raw";volume.write_bytes(final[fmt_start*512:(fmt_start+fmt_len)*512])
                        subprocess.run(["fsck.fat","-n",str(volume)],check=True)
                        subprocess.run(["mdir","-i",str(volume),"::"],check=True);volume.unlink()
                        print("PASS: independent FAT verification before NTFS format")
                        for target in (1,2):
                            start=len(content())
                            send_command(io,f"format ntfs {target} 2")
                            txt=wait_markers(q,["VERIFIED NTFS TEMPLATE QUICK FORMAT",f"TYPE WITHIN 120 SECONDS: ERASE {target} 2 ","OR TYPE CANCEL."],45,start)
                            match=re.search(rf"ERASE {target} 2 ([0-9A-F]{{8}})",txt[start:])
                            if not match:raise RuntimeError("NTFS format token not found")
                            send_command(io,f"erase {target} 2 "+match.group(1).lower())
                            wait_markers(q,["[OK] NTFS REPORT AND APPLICATION STORES READY","[OK] NTFS QUICK FORMAT VERIFIED","PARTITION TYPE 07"],300,start)
                            start=len(content())
                            send_command(io,f"volumes {target}")
                            wait_markers(q,["NTFS BOOT SECTOR RECOGNIZED"],30,start)
                            start=len(content())
                            send_command(io,f"dir {target} 2")
                            wait_markers(q,["[OK] NTFS MFT AND ROOT RECORD VALIDATED","FILE NINJAAPP.BIN","FILE NINJALOG.BIN","[OK] DIRECTORY INDEX VALIDATED","READ ONLY - NO DISK WRITES"],30,start)
                            start=len(content())
                            send_command(io,f"appload {target} 2")
                            wait_markers(q,["APP CATALOG LOADED; GENERATION: 0","READ ONLY - NO DISK WRITES"],30,start)
                    send_command(io,"halt")
                    wait_markers(q,["NINJA> halt","HALTING SAFELY."],10)
            if "NINJA-OS CRASH REPORT" in content():raise RuntimeError("unexpected crash")
        print(content())
    except (RuntimeError,OSError,ValueError) as e:
        print(content());raise SystemExit(f"FAIL: {e}")
    finally:
        q.terminate()
        try:q.wait(timeout=5)
        except subprocess.TimeoutExpired:q.kill();q.wait()
        (out/"OVMF_VARS.fd").unlink(missing_ok=True);sock.unlink(missing_ok=True)

for path,digest in fixtures:
    if hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
        raise SystemExit(f"FAIL: fixture changed: {path}")
    path.unlink()
    print(f"PASS: unchanged fixture {path.name}")
if do_format:
    final=fmt_path.read_bytes()
    fmt_before[466]=0x07
    if final[:fmt_start*512]!=fmt_before[:fmt_start*512] or final[(fmt_start+fmt_len)*512:]!=fmt_before[(fmt_start+fmt_len)*512:]:
        raise SystemExit("FAIL: NTFS format modified data outside selected partition")
    build=pathlib.Path(a.iso).resolve().parent
    for name,path,first,length in (("small",fmt_path,fmt_start,fmt_len),("acer",big_path,big_first,big_len)):
        recipe=(build/f"ntfs-{name}.ntr").read_bytes()
        volume=pathlib.Path(big_tmp.name)/f"verify-{name}.raw"
        with path.open("rb") as f,volume.open("w+b") as v:
            v.truncate(length*512)
            for lba,expected in parse(recipe):
                f.seek((first+lba)*512);actual=f.read(len(expected))
                if actual!=expected:raise SystemExit(f"FAIL: NTFS {name} metadata differs at sector {lba}")
                v.seek(lba*512);v.write(actual)
            if name=="small":
                f.seek(first*512);v.seek(0);v.write(f.read(length*512))
        checks(volume)
        assert subprocess.check_output(["ntfscat",str(volume),"/NINJALOG.BIN"])==seed()
        assert subprocess.check_output(["ntfscat",str(volume),"/NINJAAPP.BIN"])==seed(b"NINJAA01")
        volume.unlink()
        print(f"PASS: exact {name} NTFS metadata written and independently checked")
    if hash_region(big_path,0,big_first*512)!=big_prefix or hash_region(big_path,(big_first+big_len)*512,(big_disk_sectors-big_first-big_len)*512)!=big_suffix:
        raise SystemExit("FAIL: Acer geometry neighboring partition modified")
    print("PASS: exact Acer geometry, untouched neighboring sectors, guarded NTFS format")
    fmt_path.unlink();big_tmp.cleanup()
print(f"PASS: {a.firmware} {a.mode}, {a.cpu}, {a.memory} MiB RAM")

