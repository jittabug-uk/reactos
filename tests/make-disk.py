"""Build a standalone BIOS/UEFI boot disk in a newly created regular file.
Never accepts a physical target device. Uses standard GRUB bootstrap and an
MBR FAT32 boot partition; a separate small NTFS partition is a QEMU fixture.
"""
import pathlib
import shutil
import struct
import re
import stat
import subprocess
import sys
import tempfile

build=pathlib.Path(sys.argv[1]).resolve()
output=build/"Ninja-OS-v0.23-dev-virtual-disk.raw"
first,count=2048,204800
data_first,data_count=first+count,131072
disk_sectors=data_first+data_count+2048

def run(*args):
    subprocess.run([str(a) for a in args],check=True)

def part(boot,kind,start,length):
    return struct.pack("<B3sB3sII",boot,b"\xfe\xff\xff",kind,b"\xfe\xff\xff",start,length)

with tempfile.TemporaryDirectory(prefix="ninja-disk-") as temp:
    temp=pathlib.Path(temp)
    disk=temp/"disk.raw";fat=temp/"boot.raw";ntfs=temp/"data.raw"
    mbr=bytearray(512)
    struct.pack_into("<I",mbr,440,0x4e494e4a)
    mbr[446:462]=part(0x80,0xef,first,count)
    mbr[462:478]=part(0,7,data_first,data_count)
    mbr[510:]=b"\x55\xaa"
    with disk.open("xb") as f:
        f.truncate(disk_sectors*512);f.write(mbr)
    with fat.open("xb") as f:f.truncate(count*512)
    run("mformat","-i",fat,"-F","-T",count,"-H",first,"-h","255","-s","63","-v","NINJABOOT","::")
    run("mmd","-i",fat,"::/boot","::/boot/grub","::/boot/grub/fonts","::/EFI","::/EFI/BOOT")
    font=next((p for p in (pathlib.Path("/usr/share/grub/unicode.pf2"),pathlib.Path("/usr/share/grub/fonts/unicode.pf2")) if p.is_file()),None)
    if font is None:raise RuntimeError("GRUB Unicode font is missing")
    # The initial core configuration finds the uniquely labelled boot volume.
    # Its embedded FAT/partition/normal modules work without a Linux filesystem.
    early=temp/"early.cfg"
    early.write_text("search --no-floppy --label NINJABOOT --set=root\nset prefix=($root)/boot/grub\nnormal\n")
    cfg=temp/"grub.cfg"
    cfg.write_text(
        'set timeout=1\nset default=0\ninsmod all_video\nset gfxmode=1024x768x32,auto\n'
        'if loadfont /boot/grub/fonts/unicode.pf2; then\n insmod gfxterm\n terminal_output gfxterm\nfi\n'
        'set gfxpayload=keep\nmenuentry "Ninja-OS installed disk" {\n multiboot2 /boot/kernel.elf splash disk-installed\n boot\n}\n'
        'menuentry "Ninja-OS disk diagnostics" {\n multiboot2 /boot/kernel.elf diagnostic disk-installed\n boot\n}\n'
        'menuentry "Ninja-OS graphical desktop" {\n multiboot2 /boot/kernel.elf splash desktop disk-installed\n boot\n}\n')
    modules=["part_msdos","fat","search","search_label","normal","configfile","multiboot2","all_video","gfxterm","font"]
    efi=temp/"BOOTX64.EFI"
    run("grub-mkimage","-O","x86_64-efi","-d","/usr/lib/grub/x86_64-efi","-o",efi,
        "-p","/boot/grub","-c",early,*modules)
    for source,dest in ((build/"kernel.elf","::/boot/kernel.elf"),(cfg,"::/boot/grub/grub.cfg"),
                        (font,"::/boot/grub/fonts/unicode.pf2"),(efi,"::/EFI/BOOT/BOOTX64.EFI")):
        run("mcopy","-i",fat,source,dest)
    run("mcopy","-i",fat,pathlib.Path(__file__).resolve().parents[1]/"third_party/lwip/NOTICES.txt","::/LWIP-NOTICES.TXT")
    run("mcopy","-i",fat,pathlib.Path(__file__).resolve().parents[1]/"third_party/openbsd/NOTICES.txt","::/OPENBSD-NOTICES.TXT")
    with ntfs.open("xb") as f:f.truncate(data_count*512)
    run("mkntfs","-F","-Q","-L","NINJA-OS","-c","4096","-s","512","-p",data_first,"-H","255","-S","63",ntfs)
    run("ntfscp","-f",ntfs,build/"NINJALOG.BIN","/NINJALOG.BIN")
    run("ntfscp","-f",ntfs,build/"NINJAAPP.BIN","/NINJAAPP.BIN")
    sentinel=temp/"KEEP.TXT";sentinel.write_bytes(b"NTFS data preserved across Ninja-OS disk boot\n")
    run("ntfscp","-f",ntfs,sentinel,"/KEEP.TXT")
    with disk.open("r+b") as f:
        for start,source in ((first,fat),(data_first,ntfs)):
            f.seek(start*512)
            with source.open("rb") as v:shutil.copyfileobj(v,f)
    # GRUB's raw-file setup tried guessing the runner root device. Instead use
    # grub-install's supported mounted-filesystem route on a disposable loop.
    # Never accept a caller-provided device. Check its backing file and partition
    # identity before mounting, then install ONLY into this new virtual disk.
    assert disk.is_file() and not disk.is_symlink()
    loop=subprocess.check_output(["sudo","losetup","--find","--show","--partscan",str(disk)],text=True).strip()
    assert re.fullmatch(r"/dev/loop[0-9]+",loop),loop
    mount=temp/"mount";mount.mkdir()
    mounted=False
    try:
        backing=subprocess.check_output(["sudo","losetup","--noheadings","--output","BACK-FILE",loop],text=True).strip()
        assert pathlib.Path(backing).resolve()==disk.resolve(), "unexpected loop backing"
        bootdev=pathlib.Path(loop+"p1")
        sysdev=pathlib.Path("/sys/class/block")/bootdev.name
        assert stat.S_ISBLK(bootdev.stat().st_mode)
        assert sysdev.resolve().parent.name==pathlib.Path(loop).name
        assert int((sysdev/"start").read_text())==first and int((sysdev/"size").read_text())==count
        run("sudo","mount","-t","vfat","-o","nosuid,nodev,noexec",bootdev,mount)
        mounted=True
        run("sudo","grub-install","--target=i386-pc",f"--boot-directory={mount/'boot'}",
            "--no-floppy","--no-rs-codes",loop)
        run("sudo","sync","-f",mount)
    finally:
        if mounted:run("sudo","umount",mount)
        run("sudo","losetup","--detach",loop)
    with disk.open("rb") as f:
        after=f.read(512)
        assert after[:440]!=mbr[:440] and after[440:]==mbr[440:],"MBR partition table or disk signature changed"
        assert any(f.read((first-1)*512)),"missing GRUB core in embedding gap"
        f.seek(data_first*512)
        with ntfs.open("rb") as v:
            while chunk:=v.read(1024*1024):
                assert f.read(len(chunk))==chunk,"boot setup changed NTFS data"
        f.seek(first*512)
        with fat.open("wb") as v:
            remaining=count*512
            while remaining:
                chunk=f.read(min(remaining,1024*1024))
                assert chunk
                v.write(chunk);remaining-=len(chunk)
    # Validate the files used for both firmware paths after GRUB installation.
    extracted=temp/"extracted"
    for source,dest in ((build/"kernel.elf","::/boot/kernel.elf"),(cfg,"::/boot/grub/grub.cfg"),
                        (efi,"::/EFI/BOOT/BOOTX64.EFI")):
        run("mcopy","-i",fat,dest,extracted)
        assert extracted.read_bytes()==source.read_bytes(),f"installed file differs: {dest}"
        extracted.unlink()
    # Output is a fresh regular file in the build folder, never an existing device.
    if output.exists():
        assert output.is_file() and not output.is_symlink()
        output.unlink()
    with output.open("xb") as f,disk.open("rb") as src:shutil.copyfileobj(src,f)
    print("PASS: standalone BIOS/UEFI disk assembled; NTFS data unchanged and boot files verified")
