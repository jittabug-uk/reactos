"""Use GRUB's standard BIOS and UEFI loader, with the independent kernel."""
import pathlib, shutil, subprocess, sys, tempfile
kernel,output,mode,*recipes=sys.argv[1:]
for tool in ("grub-mkrescue","grub-file","xorriso","mformat"):
    if not shutil.which(tool):
        raise SystemExit(f"Missing {tool}; install GRUB BIOS/UEFI ISO build tools")
subprocess.run(["grub-file","--is-x86-multiboot2",kernel],check=True)
with tempfile.TemporaryDirectory() as temp:
    root=pathlib.Path(temp)
    (root/"boot/grub").mkdir(parents=True)
    shutil.copyfile(kernel,root/"boot/kernel.elf")
    shutil.copyfile(pathlib.Path(__file__).resolve().parents[1]/"third_party/lwip/NOTICES.txt",root/"LWIP-NOTICES.TXT")
    shutil.copyfile(pathlib.Path(__file__).resolve().parents[1]/"third_party/openbsd/NOTICES.txt",root/"OPENBSD-NOTICES.TXT")
    modules=""
    for recipe in recipes:
        source=pathlib.Path(recipe)
        shutil.copyfile(source,root/"boot"/source.name)
        kind="ninja-boot" if source.suffix==".nbr" else "ninja-ntfs"
        modules+=f" module2 /boot/{source.name} {kind}\n"
    normal='menuentry "Ninja-OS" {\n multiboot2 /boot/kernel.elf splash\n'+modules+' boot\n}\n'
    diagnostic='menuentry "Ninja-OS - text diagnostics" {\n multiboot2 /boot/kernel.elf diagnostic\n'+modules+' boot\n}\n'
    desktop='menuentry "Ninja-OS - graphical desktop" {\n multiboot2 /boot/kernel.elf splash desktop\n'+modules+' boot\n}\n'
    panic='menuentry "Ninja-OS - intentional crash test" {\n multiboot2 /boot/kernel.elf panic-test\n boot\n}\n'
    (root/"boot/grub/grub.cfg").write_text(
        "set timeout=3\nset default="+("2" if mode=="panic-test" else "0")+"\n"+
        "insmod all_video\nset gfxmode=1024x768x32,auto\n"
        "if loadfont /boot/grub/fonts/unicode.pf2; then\n insmod gfxterm\n terminal_output gfxterm\nfi\n"
        "set gfxpayload=keep\n"+normal+diagnostic+panic+desktop
    )
    subprocess.run(["grub-mkrescue","-o",output,str(root)],check=True)
