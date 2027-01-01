CC ?= gcc
LD ?= ld
CFLAGS := -m64 -march=x86-64 -mtune=generic -mno-bmi -mno-bmi2 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -mno-red-zone -mgeneral-regs-only -Wall -Wextra -Werror -O2 -g
LDFLAGS := -m elf_x86_64 -nostdlib -z max-page-size=0x1000 -T src/linker.ld
BUILD := build
LWIP_DIR := third_party/lwip/src
LWIP_INCLUDES := -Inetport -I$(LWIP_DIR)/include
LWIP_SRC := $(wildcard $(LWIP_DIR)/core/*.c $(LWIP_DIR)/core/ipv4/*.c) $(LWIP_DIR)/netif/ethernet.c
LWIP_HEADERS := $(shell find $(LWIP_DIR)/include -type f -name '*.h')
BEAR_DIR := third_party/bearssl
BEAR_SRC := $(BEAR_DIR)/src/aead/ccm.c $(BEAR_DIR)/src/codec/dec32be.c $(BEAR_DIR)/src/codec/enc32be.c $(BEAR_DIR)/src/hash/sha1.c $(BEAR_DIR)/src/mac/hmac.c $(BEAR_DIR)/src/symcipher/aes_ct.c $(BEAR_DIR)/src/symcipher/aes_ct_cbcdec.c $(BEAR_DIR)/src/symcipher/aes_ct_ctrcbc.c $(BEAR_DIR)/src/symcipher/aes_ct_dec.c $(BEAR_DIR)/src/symcipher/aes_ct_enc.c $(BEAR_DIR)/src/hash/sha2small.c $(BEAR_DIR)/src/rand/hmac_drbg.c
BEAR_ALL_SRC := $(filter-out $(BEAR_DIR)/src/rand/sysrng.c,$(wildcard $(BEAR_DIR)/src/*/*.c))
BEAR_KERNEL_FLAGS := -Icryptport -Inetport/freestanding
BEAR_HEADERS := $(wildcard $(BEAR_DIR)/inc/*.h $(BEAR_DIR)/src/*.h)
BEAR_FLAGS := -DBR_INT128=0 -DBR_UMUL128=0 -DBR_USE_UNIX_TIME=0 -DBR_USE_WIN32_TIME=0 -DBR_USE_GETENTROPY=0 -DBR_USE_URANDOM=0 -DBR_USE_WIN32_RAND=0 -DBR_RDRAND=0 -DBR_AES_X86NI=0 -DBR_SSE2=0 -DBR_LE_UNALIGNED=0 -DBR_BE_UNALIGNED=0 -I$(BEAR_DIR)/inc -I$(BEAR_DIR)/src
BEAR_OBJS := $(patsubst $(BEAR_DIR)/src/%.c,$(BUILD)/bearssl/%.o,$(BEAR_ALL_SRC))
LWIP_OBJS := $(patsubst $(LWIP_DIR)/%.c,$(BUILD)/lwip/%.o,$(LWIP_SRC))
OBJS := $(BUILD)/boot.o $(BUILD)/interrupts.o $(BUILD)/kernel.o $(BUILD)/report.o $(BUILD)/console.o $(BUILD)/logo.o $(BUILD)/memory.o $(BUILD)/vm.o $(BUILD)/user-image.o $(BUILD)/user-image-boot.o $(BUILD)/user-transition.o $(BUILD)/user-syscall.o $(BUILD)/user-task.o $(BUILD)/user-transition-asm.o $(BUILD)/user-probe.o $(BUILD)/devices.o $(BUILD)/pci.o $(BUILD)/ata.o $(BUILD)/ahci.o $(BUILD)/partition.o $(BUILD)/volume.o $(BUILD)/fat32.o $(BUILD)/ntfs_recipe.o $(BUILD)/ntfs.o $(BUILD)/logstore.o $(BUILD)/install.o $(BUILD)/desktop.o $(BUILD)/browser.o $(BUILD)/apps.o $(BUILD)/rtc.o $(BUILD)/usb.o $(BUILD)/usb-hub.o $(BUILD)/fatread.o $(BUILD)/storage.o $(BUILD)/network.o $(BUILD)/rtl8139.o $(BUILD)/rtl8139-pci.o $(BUILD)/bcm57785-rings.o $(BUILD)/bcm57785-control.o $(BUILD)/bcm57785-hw.o $(BUILD)/bcm57785-reset.o $(BUILD)/ar9287-eeprom.o $(BUILD)/ar9287-scan.o $(BUILD)/ar9287-tx.o $(BUILD)/wpa2.o $(BUILD)/wifi-net.o $(BUILD)/wifi-ccmp.o $(BUILD)/wifi-crypto.o $(BUILD)/entropy.o $(BEAR_OBJS) $(BUILD)/ar9287-link.o $(BUILD)/https.o $(BUILD)/ninja-tls.o $(BUILD)/net-runtime.o $(LWIP_OBJS)
.PHONY: all test iso panic-iso clean
all: $(BUILD)/kernel.elf
$(BUILD):
	mkdir -p $@
$(BUILD)/%.o: src/%.c src/report.h src/console.h src/memory.h src/user-image.h src/user-transition.h src/user-syscall.h src/user-task.h src/user-abi.h src/devices.h src/pci.h src/ata.h src/ahci.h src/partition.h src/volume.h src/fat32.h src/ntfs_recipe.h src/ntfs.h src/logstore.h src/install.h src/desktop.h src/browser.h src/apps.h src/rtc.h src/usb.h src/usb-hub.h src/fatread.h src/storage.h src/network.h src/rtl8139.h src/bcm57785-rings.h src/bcm57785-control.h src/bcm57785-hw.h src/bcm57785-reset.h src/ar9287-eeprom.h src/ar9287-scan.h src/ar9287-tx.h src/ar9287-ini-data.h src/wpa2.h src/wifi-net.h src/wifi-ccmp.h src/wifi-crypto.h src/ar9287-link.h src/https.h src/ninja-tls.h src/entropy.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/bearssl/%.o: $(BEAR_DIR)/src/%.c $(BEAR_HEADERS) cryptport/string.h netport/freestanding/stdlib.h Makefile | $(BUILD)
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(BEAR_KERNEL_FLAGS) $(BEAR_FLAGS) -c $< -o $@
$(BUILD)/wifi-crypto.o: src/wifi-crypto.c src/wifi-crypto.h src/wpa2.h src/wifi-ccmp.h $(BEAR_HEADERS) cryptport/string.h netport/freestanding/stdlib.h Makefile | $(BUILD)
	$(CC) $(CFLAGS) $(BEAR_KERNEL_FLAGS) $(BEAR_FLAGS) -c $< -o $@
$(BUILD)/entropy.o: src/entropy.c src/entropy.h $(BEAR_HEADERS) cryptport/string.h netport/freestanding/stdlib.h Makefile | $(BUILD)
	$(CC) $(CFLAGS) $(BEAR_KERNEL_FLAGS) $(BEAR_FLAGS) -c $< -o $@
$(BUILD)/ninja-tls.o: src/ninja-tls.c src/ninja-tls.h src/tls-roots.h src/https.h src/entropy.h $(BEAR_HEADERS) Makefile | $(BUILD)
	$(CC) $(CFLAGS) $(BEAR_KERNEL_FLAGS) $(BEAR_FLAGS) -c $< -o $@
$(BUILD)/ninja-tls-test: tests/ninja-tls-test.c src/ninja-tls.c src/ninja-tls.h src/tls-roots.h src/https.c src/network.c $(BEAR_ALL_SRC) $(BEAR_HEADERS) $(LWIP_HEADERS) Makefile | $(BUILD)
	$(CC) -DNINJA_TLS_TEST -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections -Isrc $(BEAR_FLAGS) $(LWIP_INCLUDES) tests/ninja-tls-test.c src/ninja-tls.c src/https.c src/network.c $(BEAR_ALL_SRC) -lssl -lcrypto -o $@
$(BUILD)/entropy-test: tests/entropy-test.c src/entropy.c src/entropy.h $(BEAR_SRC) $(BEAR_HEADERS) Makefile | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -fno-sanitize-recover=all -Isrc $(BEAR_FLAGS) tests/entropy-test.c src/entropy.c $(BEAR_SRC) -o $@
$(BUILD)/lwip/%.o: $(LWIP_DIR)/%.c netport/lwipopts.h netport/arch/cc.h netport/freestanding/stdlib.h $(LWIP_HEADERS) | $(BUILD)
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Inetport/freestanding $(LWIP_INCLUDES) -c $< -o $@
$(BUILD)/network.o: src/network.c src/network.h src/https.h netport/lwipopts.h netport/arch/cc.h netport/freestanding/stdlib.h $(LWIP_HEADERS) | $(BUILD)
	$(CC) $(CFLAGS) -Inetport/freestanding $(LWIP_INCLUDES) -c $< -o $@
$(BUILD)/net-runtime.o: netport/runtime.c netport/freestanding/stdlib.h | $(BUILD)
	$(CC) $(CFLAGS) -fno-builtin -c $< -o $@
$(BUILD)/network-test: tests/network-test.c tests/https-test.c tests/wifi-ccmp-provider.c src/network.c src/network.h src/wifi-net.c src/wifi-net.h src/wifi-ccmp.c src/wifi-ccmp.h src/entropy.c src/entropy.h src/ar9287-link.c src/ar9287-link.h src/ar9287-tx.c src/ar9287-tx.h src/ar9287-scan.c src/ar9287-scan.h src/ar9287-ini-data.h src/ar9287-eeprom.h src/wpa2.c src/wpa2.h src/https.c src/https.h src/wifi-crypto.c src/wifi-crypto.h $(BEAR_SRC) $(BEAR_HEADERS) src/bcm57785-rings.c src/bcm57785-rings.h $(LWIP_SRC) netport/lwipopts.h netport/arch/cc.h netport/freestanding/stdlib.h $(LWIP_HEADERS) Makefile | $(BUILD)
	$(CC) -DNINJA_STATION_TEST -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -fno-sanitize-recover=all -Isrc $(LWIP_INCLUDES) $(BEAR_FLAGS) tests/network-test.c tests/https-test.c tests/wifi-ccmp-provider.c src/network.c src/wifi-net.c src/wifi-ccmp.c src/entropy.c src/ar9287-link.c src/ar9287-tx.c src/ar9287-scan.c src/wpa2.c src/https.c src/bcm57785-rings.c src/wifi-crypto.c $(BEAR_SRC) $(LWIP_SRC) -lssl -lcrypto -o $@
$(BUILD)/rtl8139-test: tests/rtl8139-test.c src/rtl8139.c src/rtl8139.h src/network.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/rtl8139-test.c src/rtl8139.c -o $@
$(BUILD)/%.o: src/%.S | $(BUILD)
	$(CC) -m64 -march=x86-64 -mtune=generic -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/ninja-logo.rgb565: assets/ninja-logo.rgb565.zlib.b64 tests/logo_asset.py | $(BUILD)
	python3 tests/logo_asset.py $< $@
$(BUILD)/logo.o: $(BUILD)/ninja-logo.rgb565
$(BUILD)/user-probe-app.o: tests/user-probe.S src/user-abi.h | $(BUILD)
	$(CC) -m64 -c $< -o $@
HELIUM_PORT := browser-source/ninja-port
HELIUM_SDK_FLAGS := -std=gnu++20 -m64 -mcmodel=large -ffreestanding -fno-pie -fno-pic -fno-exceptions -fno-rtti -fno-stack-protector -mno-red-zone -mgeneral-regs-only -fno-asynchronous-unwind-tables -fno-unwind-tables -Wall -Wextra -Werror -O2 -D__ninja__ -nostdinc -isystem $(shell $(CXX) -print-file-name=include) -I$(HELIUM_PORT)/sdk/include -I$(HELIUM_PORT)/chromium-probe -Isrc
HELIUM_HEADERS := $(shell find $(HELIUM_PORT)/sdk/include $(HELIUM_PORT)/chromium-probe \( -name '*.h' -o -name 'new' \))
$(BUILD)/helium-sdk.o: $(HELIUM_PORT)/sdk/file.cc $(HELIUM_HEADERS) src/user-abi.h Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) -c $< -o $@
$(BUILD)/helium-memory.o: $(HELIUM_PORT)/sdk/memory.cc $(HELIUM_HEADERS) src/user-abi.h Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) -c $< -o $@
$(BUILD)/helium-memory-host.o: $(HELIUM_PORT)/sdk/memory.cc $(HELIUM_HEADERS) src/user-abi.h Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) -DNINJA_MEMORY_HOST_TEST -Dmalloc=ninja_malloc -Dcalloc=ninja_calloc -Drealloc=ninja_realloc -Dfree=ninja_free -Dmemcpy=ninja_memcpy -Dmemmove=ninja_memmove -Dmemset=ninja_memset -Dmemcmp=ninja_memcmp -Dstrlen=ninja_strlen -fsanitize=undefined,bounds -fno-sanitize-recover=all -c $< -o $@
$(BUILD)/helium-memory-test: tests/helium-memory-test.cc $(BUILD)/helium-memory-host.o src/user-abi.h
	$(CXX) -std=c++20 -O2 -Wall -Wextra -Werror -no-pie -fsanitize=undefined,bounds -fno-sanitize-recover=all -Isrc $(filter %.cc %.o,$^) -o $@
$(BUILD)/helium-cxx-runtime.o: $(HELIUM_PORT)/sdk/cxx-runtime.cc $(HELIUM_HEADERS) src/user-abi.h Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) -c $< -o $@
$(BUILD)/helium-thread.o: $(HELIUM_PORT)/sdk/thread.cc $(HELIUM_HEADERS) src/user-abi.h Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) -c $< -o $@
$(BUILD)/helium-thread-host.o: $(HELIUM_PORT)/sdk/thread.cc $(HELIUM_HEADERS) src/user-abi.h Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) -DNINJA_THREAD_HOST_TEST -fsanitize=undefined,bounds -fno-sanitize-recover=all -c $< -o $@
$(BUILD)/helium-thread-test: tests/helium-thread-test.cc $(BUILD)/helium-thread-host.o src/user-abi.h
	$(CXX) -std=c++20 -O2 -Wall -Wextra -Werror -no-pie -pthread -fsanitize=undefined,bounds -fno-sanitize-recover=all -Isrc $(filter %.cc %.o,$^) -o $@
$(BUILD)/helium-thread-probe.o: tests/helium-thread-probe.cc $(HELIUM_HEADERS) src/user-abi.h Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) -c $< -o $@
HELIUM_STREAM_HOST_FLAGS := -Dfopen=ninja_stream_fopen -Dfclose=ninja_stream_fclose -Dfread=ninja_stream_fread -Dfwrite=ninja_stream_fwrite -Dfflush=ninja_stream_fflush -Dfseek=ninja_stream_fseek -Dftell=ninja_stream_ftell -Dfeof=ninja_stream_feof -Dferror=ninja_stream_ferror -Dclearerr=ninja_stream_clearerr -Dfgetc=ninja_stream_fgetc -Dfputc=ninja_stream_fputc -Dopen=ninja_stream_open -Dread=ninja_stream_read -Dwrite=ninja_stream_write -Dlseek=ninja_stream_lseek -Dclose=ninja_stream_close -Dremove=ninja_stream_remove
$(BUILD)/helium-stream-host.o: $(HELIUM_PORT)/sdk/stream.cc $(HELIUM_HEADERS) Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) $(HELIUM_STREAM_HOST_FLAGS) -fsanitize=undefined,bounds -fno-sanitize-recover=all -c $< -o $@
$(BUILD)/helium-stream-host-probe.o: tests/helium-stream-probe.cc $(HELIUM_HEADERS) Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) $(HELIUM_STREAM_HOST_FLAGS) -fsanitize=undefined,bounds -fno-sanitize-recover=all -c $< -o $@
$(BUILD)/helium-stream-test: tests/helium-stream-test.cc $(BUILD)/helium-stream-host.o $(BUILD)/helium-stream-host-probe.o
	$(CXX) -std=c++20 -O2 -Wall -Wextra -Werror -no-pie -fsanitize=undefined,bounds -fno-sanitize-recover=all $(filter %.cc %.o,$^) -o $@
$(BUILD)/helium-stream.o: $(HELIUM_PORT)/sdk/stream.cc $(HELIUM_HEADERS) Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) -c $< -o $@
$(BUILD)/helium-stream-probe.o: tests/helium-stream-probe.cc $(HELIUM_HEADERS) Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) -c $< -o $@
$(BUILD)/helium-compat-probe.o: tests/helium-compat-probe.cc $(HELIUM_HEADERS) src/user-abi.h Makefile | $(BUILD)
	$(CXX) $(HELIUM_SDK_FLAGS) -c $< -o $@
$(BUILD)/user-probe.elf: $(BUILD)/user-probe-app.o $(BUILD)/helium-sdk.o $(BUILD)/helium-memory.o $(BUILD)/helium-cxx-runtime.o $(BUILD)/helium-thread.o $(BUILD)/helium-thread-probe.o $(BUILD)/helium-stream.o $(BUILD)/helium-stream-probe.o $(BUILD)/helium-compat-probe.o tests/user-probe.ld
	$(LD) -m elf_x86_64 -nostdlib -z max-page-size=0x1000 -T tests/user-probe.ld -o $@ $(filter %.o,$^)
$(BUILD)/windows-probe.o: tests/windows-probe.S | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/windows-probe.exe: $(BUILD)/windows-probe.o tests/windows-probe.ld Makefile
	$(LD) -mi386pep --image-base 0x100000000000 --disable-reloc-section --disable-dynamicbase --nxcompat --build-id=none --file-alignment 0x200 --section-alignment 0x1000 --subsystem console --entry windows_entry --no-insert-timestamp -T tests/windows-probe.ld -o $@ $<
$(BUILD)/windows-reloc-probe.o: tests/windows-reloc-probe.S | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/windows-reloc-probe.obj: $(BUILD)/windows-reloc-probe.o
	objcopy -O pe-x86-64 $< $@
$(BUILD)/windows-reloc-probe.exe: $(BUILD)/windows-reloc-probe.obj tests/windows-reloc-probe.ld Makefile
	$(LD) -mi386pep --image-base 0x140000000 --enable-reloc-section --dynamicbase --nxcompat --build-id=none --file-alignment 0x200 --section-alignment 0x1000 --subsystem console --entry windows_reloc_entry --no-insert-timestamp -T tests/windows-reloc-probe.ld -o $@ $<
# Fixed-base genuine EXE/DLL pair; no Windows system DLL is copied or stubbed.
PE_LINK_FLAGS := -mi386pep --disable-reloc-section --disable-dynamicbase --nxcompat --build-id=none --file-alignment 0x200 --section-alignment 0x1000 --no-insert-timestamp
$(BUILD)/windows-dll-probe.o: tests/windows-dll-probe.S | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/windows-import-probe.o: tests/windows-import-probe.S | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/ninjaprobe.dll $(BUILD)/ninjaprobe.a &: $(BUILD)/windows-dll-probe.o Makefile
	$(LD) $(PE_LINK_FLAGS) --shared --entry 0 --image-base 0x100000080000 --export-all-symbols --out-implib $(BUILD)/ninjaprobe.a -o $(BUILD)/ninjaprobe.dll $<
$(BUILD)/windows-import-probe.exe: $(BUILD)/windows-import-probe.o $(BUILD)/ninjaprobe.a Makefile
	$(LD) $(PE_LINK_FLAGS) --image-base 0x100000000000 --subsystem console --entry windows_import_entry -o $@ $(filter %.o %.a,$^)
$(BUILD)/win32-process.o: src/win32-process.S src/user-abi.h | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -Isrc -c $< -o $@
$(BUILD)/windows-ntdll-probe.o: tests/windows-ntdll-probe.S | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/ntdll.dll $(BUILD)/ntdll.a &: $(BUILD)/windows-ntdll-probe.o tests/windows-ntdll.def Makefile
	$(LD) -mi386pep --enable-reloc-section --dynamicbase --nxcompat --build-id=none --file-alignment 0x200 --section-alignment 0x1000 --no-insert-timestamp --shared --entry NinjaDllEntry --image-base 0x180000000 --exclude-all-symbols --out-implib $(BUILD)/ntdll.a -o $(BUILD)/ntdll.dll $(filter %.o %.def,$^)
$(BUILD)/win32-process-dual.o: src/win32-process.S src/user-abi.h | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -Isrc -DNINJA_DUAL_DEP -c $< -o $@
$(BUILD)/dual/kernel32.dll $(BUILD)/dual/kernel32.a &: $(BUILD)/win32-process-dual.o $(BUILD)/ntdll.a tests/windows-kernel32-dual.def Makefile
	mkdir -p $(BUILD)/dual
	$(LD) $(PE_LINK_FLAGS) --shared --entry 0 --image-base 0x100000080000 --exclude-all-symbols --out-implib $(BUILD)/dual/kernel32.a -o $(BUILD)/dual/kernel32.dll $(filter %.o %.a %.def,$^)
$(BUILD)/windows-dual-fixed.o: tests/windows-dual-probe.S | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/windows-dual-fixed.exe: $(BUILD)/windows-dual-fixed.o $(BUILD)/dual/kernel32.a $(BUILD)/ntdll.a Makefile
	$(LD) $(PE_LINK_FLAGS) --image-base 0x100000000000 --subsystem console --entry windows_dual_entry -o $@ $(filter %.o %.a,$^)
# Compile actual C with the Microsoft x64 ABI, then link a relocatable PE.
$(BUILD)/windows-dual-probe.o: tests/windows-dual-probe.c src/user-abi.h | $(BUILD)
	$(CC) -m64 -mabi=ms -mcmodel=large -Isrc -ffreestanding -fno-pie -fno-pic -fno-ident -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -mno-red-zone -mgeneral-regs-only -Wall -Wextra -Werror -O2 -c $< -o $@
$(BUILD)/windows-tls-probe.o: tests/windows-tls-probe.S src/user-abi.h | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -Isrc -c $< -o $@
$(BUILD)/windows-dual-probe.exe: $(BUILD)/windows-dual-probe.o $(BUILD)/windows-tls-probe.o $(BUILD)/dual/kernel32.a $(BUILD)/ntdll.a tests/pe-import-ordinal.py Makefile
	$(LD) -mi386pep --image-base 0x140000000 --enable-reloc-section --dynamicbase --nxcompat --build-id=none --file-alignment 0x200 --section-alignment 0x1000 --subsystem console --entry windows_dual_entry --no-insert-timestamp -o $@ $(filter %.o %.a,$^)
	python3 tests/pe-import-ordinal.py $@
$(BUILD)/windows-api-probe.o: tests/windows-api-probe.S | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/kernel32.dll $(BUILD)/kernel32.a &: $(BUILD)/win32-process.o Makefile
	$(LD) $(PE_LINK_FLAGS) --shared --entry 0 --image-base 0x100000080000 --export-all-symbols --out-implib $(BUILD)/kernel32.a -o $(BUILD)/kernel32.dll $<
$(BUILD)/windows-api-probe.exe: $(BUILD)/windows-api-probe.o $(BUILD)/kernel32.a tests/pe-import-variant.py Makefile
	$(LD) $(PE_LINK_FLAGS) --image-base 0x100000000000 --subsystem console --entry windows_api_entry -o $@ $(filter %.o %.a,$^)
	python3 tests/pe-import-variant.py $@
$(BUILD)/windows-lifecycle-probe.o: tests/windows-lifecycle-probe.S | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/windows-lifecycle-probe.exe: $(BUILD)/windows-lifecycle-probe.o $(BUILD)/kernel32.a Makefile
	$(LD) $(PE_LINK_FLAGS) --image-base 0x100000000000 --subsystem console --entry windows_lifecycle_entry -o $@ $(filter %.o %.a,$^)
$(BUILD)/windows-storage-probe.o: tests/windows-storage-probe.S | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/windows-storage-probe.exe: $(BUILD)/windows-storage-probe.o $(BUILD)/kernel32.a Makefile
	$(LD) $(PE_LINK_FLAGS) --image-base 0x100000000000 --subsystem console --entry windows_storage_entry -o $@ $(filter %.o %.a,$^)
$(BUILD)/windows-write-probe.o: tests/windows-write-probe.S | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/windows-write-probe.obj: $(BUILD)/windows-write-probe.o
	objcopy -O pe-x86-64 $< $@
$(BUILD)/windows-write-probe.exe: $(BUILD)/windows-write-probe.obj $(BUILD)/kernel32.a Makefile
	$(LD) -mi386pep --image-base 0x140000000 --enable-reloc-section --dynamicbase --nxcompat --build-id=none --file-alignment 0x200 --section-alignment 0x1000 --subsystem console --entry windows_write_entry --no-insert-timestamp -o $@ $(filter %.obj %.a,$^)
$(BUILD)/windows-ntkernel-probe.o: tests/windows-ntkernel-probe.S src/user-abi.h | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -Isrc -c $< -o $@
$(BUILD)/ntoskrnl.exe $(BUILD)/ntoskrnl.a &: $(BUILD)/windows-ntkernel-probe.o Makefile
	$(LD) $(PE_LINK_FLAGS) --shared --entry 0 --subsystem native --image-base 0x100000080000 --export-all-symbols --out-implib $(BUILD)/ntoskrnl.a -o $(BUILD)/ntoskrnl.exe $<
$(BUILD)/windows-driver-probe.o: tests/windows-driver-probe.S src/user-abi.h | $(BUILD)
	$(CC) -m64 -ffreestanding -fno-pie -Isrc -c $< -o $@
$(BUILD)/windows-driver-probe.obj: $(BUILD)/windows-driver-probe.o
	objcopy -O pe-x86-64 $< $@
$(BUILD)/windows-driver-probe.sys: $(BUILD)/windows-driver-probe.obj $(BUILD)/ntoskrnl.a Makefile
	$(LD) -mi386pep --image-base 0x140000000 --enable-reloc-section --dynamicbase --nxcompat --build-id=none --file-alignment 0x200 --section-alignment 0x1000 --subsystem native --entry DriverEntry --no-insert-timestamp -o $@ $(filter %.obj %.a,$^)
$(BUILD)/ntdll-abi-test: tests/ntdll-abi-test.c $(BUILD)/windows-ntdll-probe.o $(BUILD)/win32-process-dual.o $(BUILD)/windows-tls-probe.o src/user-abi.h
	$(CC) -m64 -std=c11 -O2 -Wall -Wextra -Werror -Isrc -no-pie -Wl,-z,noexecstack $(filter %.c %.o,$^) -o $@
$(BUILD)/ntdriver-abi-test: tests/ntdriver-abi-test.c $(BUILD)/windows-driver-probe.o $(BUILD)/windows-ntkernel-probe.o src/user-abi.h
	$(CC) -m64 -std=c11 -O2 -Wall -Wextra -Werror -Isrc -no-pie -Wl,-z,noexecstack $(filter %.c %.o,$^) -o $@
$(BUILD)/user-probe.o: $(BUILD)/windows-dual-probe.exe $(BUILD)/dual/kernel32.dll $(BUILD)/ntdll.dll $(BUILD)/windows-driver-probe.sys $(BUILD)/ntoskrnl.exe $(BUILD)/windows-write-probe.exe $(BUILD)/windows-storage-probe.exe $(BUILD)/windows-reloc-probe.exe $(BUILD)/user-probe.elf $(BUILD)/windows-probe.exe $(BUILD)/windows-import-probe.exe $(BUILD)/ninjaprobe.dll $(BUILD)/windows-api-probe.exe $(BUILD)/windows-lifecycle-probe.exe $(BUILD)/kernel32.dll
$(BUILD)/user-transition-asm.o: src/user-transition.S | $(BUILD)
	$(CC) -m64 -march=x86-64 -mtune=generic -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/user-image-test: tests/user-image-test.c src/user-image.c src/user-image.h src/user-syscall.c src/user-task.c src/user-syscall.h src/user-task.h src/user-abi.h src/memory.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -fno-sanitize-recover=all -Isrc tests/user-image-test.c src/user-image.c src/user-syscall.c src/user-task.c -o $@
$(BUILD)/kernel.elf: $(OBJS) src/linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS)
$(BUILD)/report-test: tests/report-test.c src/report.c src/report.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/report-test.c src/report.c -o $@
$(BUILD)/memory-test: tests/memory-test.c src/memory.c src/memory.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/memory-test.c src/memory.c -o $@
$(BUILD)/partition-test: tests/partition-test.c src/partition.c src/partition.h src/volume.h src/fat32.h src/ntfs_recipe.h src/ntfs.h src/logstore.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/partition-test.c src/partition.c -o $@
$(BUILD)/fat32-test: tests/fat32-test.c src/fat32.c src/fat32.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/fat32-test.c src/fat32.c src/volume.c -o $@
$(BUILD)/recipe-test: tests/recipe-test.c src/ntfs_recipe.c src/ntfs_recipe.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/recipe-test.c src/ntfs_recipe.c src/volume.c -o $@
$(BUILD)/ntfs-test: tests/ntfs-test.c src/ntfs.c src/ntfs.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/ntfs-test.c src/ntfs.c src/volume.c -o $@
$(BUILD)/ntfs-image-test: tests/ntfs-image-test.c src/ntfs.c src/ntfs.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/ntfs-image-test.c src/ntfs.c src/volume.c -o $@
$(BUILD)/NINJALOG.BIN: tests/log_seed.py | $(BUILD)
	python3 tests/log_seed.py $@
$(BUILD)/NINJAAPP.BIN: tests/log_seed.py | $(BUILD)
	python3 tests/log_seed.py $@
$(BUILD)/appstore-test: tests/appstore-test.c src/apps.c src/apps.h src/logstore.c src/logstore.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/appstore-test.c src/apps.c src/logstore.c -o $@
$(BUILD)/ntfs-create-test: tests/ntfs-create-test.c src/ntfs.c src/ntfs.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/ntfs-create-test.c src/ntfs.c src/volume.c -o $@
$(BUILD)/logstore-test: tests/logstore-test.c src/logstore.c src/logstore.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/logstore-test.c src/logstore.c -o $@
$(BUILD)/console-test: tests/console-test.c src/console.c src/console.h $(BUILD)/logo.o | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/console-test.c src/console.c $(BUILD)/logo.o -o $@
$(BUILD)/install-test: tests/install-test.c src/install.c src/install.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/install-test.c src/install.c src/volume.c -o $@
$(BUILD)/keyboard-test: tests/keyboard-test.c src/devices.c src/devices.h src/desktop.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/keyboard-test.c src/devices.c -o $@
$(BUILD)/desktop-test: tests/desktop-test.c src/desktop.c src/browser.c src/browser.h src/desktop.h src/ar9287-scan.h src/ar9287-eeprom.h src/apps.c src/apps.h src/rtc.c src/rtc.h src/console.c src/console.h $(BUILD)/logo.o | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/desktop-test.c src/desktop.c src/browser.c src/apps.c src/rtc.c src/console.c $(BUILD)/logo.o -o $@
$(BUILD)/fatread-test: tests/fatread-test.c src/fatread.c src/fatread.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/fatread-test.c src/fatread.c src/volume.c -o $@
$(BUILD)/usb-hub-test: tests/usb-hub-test.c src/usb-hub.c src/usb-hub.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/usb-hub-test.c src/usb-hub.c -o $@
$(BUILD)/bcm57785-rings-test: tests/bcm57785-rings-test.c src/bcm57785-rings.c src/bcm57785-rings.h src/network.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/bcm57785-rings-test.c src/bcm57785-rings.c -o $@
$(BUILD)/bcm57785-control-test: tests/bcm57785-control-test.c src/bcm57785-control.c src/bcm57785-control.h src/bcm57785-hw.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/bcm57785-control-test.c src/bcm57785-control.c -o $@
$(BUILD)/bcm57785-hw-test: tests/bcm57785-hw-test.c src/bcm57785-hw.c src/bcm57785-hw.h src/bcm57785-rings.c src/bcm57785-rings.h src/network.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/bcm57785-hw-test.c src/bcm57785-hw.c src/bcm57785-rings.c -o $@
$(BUILD)/bcm57785-reset-test: tests/bcm57785-reset-test.c src/bcm57785-reset.c src/bcm57785-reset.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/bcm57785-reset-test.c src/bcm57785-reset.c -o $@
$(BUILD)/ar9287-eeprom-test: tests/ar9287-eeprom-test.c src/ar9287-eeprom.c src/ar9287-eeprom.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/ar9287-eeprom-test.c src/ar9287-eeprom.c -o $@
$(BUILD)/ar9287-tx-test: tests/ar9287-tx-test.c src/ar9287-tx.c src/ar9287-tx.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/ar9287-tx-test.c src/ar9287-tx.c -o $@
$(BUILD)/ar9287-scan-test: tests/ar9287-scan-test.c src/ar9287-scan.c src/ar9287-scan.h src/ar9287-ini-data.h src/ar9287-eeprom.h src/wpa2.c src/wpa2.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/ar9287-scan-test.c src/ar9287-scan.c src/wpa2.c -o $@
$(BUILD)/browser-test: tests/browser-test.c src/browser.c src/browser.h | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/browser-test.c src/browser.c -o $@
$(BUILD)/wpa2-test: tests/wpa2-test.c src/wpa2.c src/wpa2.h src/wifi-crypto.c src/wifi-crypto.h $(BEAR_SRC) $(BEAR_HEADERS) Makefile | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined,bounds -fno-sanitize-recover=all -Isrc $(BEAR_FLAGS) tests/wpa2-test.c src/wpa2.c src/wifi-crypto.c $(BEAR_SRC) -lcrypto -o $@
test: $(BUILD)/ntdll-abi-test $(BUILD)/windows-dual-fixed.exe $(BUILD)/windows-dual-probe.exe $(BUILD)/dual/kernel32.dll $(BUILD)/ntdll.dll $(BUILD)/ntdriver-abi-test $(BUILD)/windows-driver-probe.sys $(BUILD)/ntoskrnl.exe $(BUILD)/windows-write-probe.exe $(BUILD)/windows-storage-probe.exe $(BUILD)/windows-reloc-probe.exe $(BUILD)/windows-lifecycle-probe.exe $(BUILD)/windows-api-probe.exe $(BUILD)/kernel32.dll $(BUILD)/windows-probe.exe $(BUILD)/windows-import-probe.exe $(BUILD)/ninjaprobe.dll $(BUILD)/helium-stream-test $(BUILD)/helium-thread-test $(BUILD)/helium-memory-test $(BUILD)/user-image-test $(BUILD)/user-probe.elf $(BUILD)/ninja-tls-test $(BUILD)/entropy-test $(BUILD)/keyboard-test $(BUILD)/ar9287-tx-test $(BUILD)/wpa2-test $(BUILD)/browser-test $(BUILD)/ar9287-scan-test $(BUILD)/bcm57785-reset-test $(BUILD)/ar9287-eeprom-test $(BUILD)/bcm57785-hw-test $(BUILD)/bcm57785-control-test $(BUILD)/bcm57785-rings-test $(BUILD)/usb-hub-test $(BUILD)/rtl8139-test $(BUILD)/network-test $(BUILD)/appstore-test $(BUILD)/NINJAAPP.BIN $(BUILD)/fatread-test $(BUILD)/desktop-test $(BUILD)/install-test $(BUILD)/console-test $(BUILD)/logstore-test $(BUILD)/NINJALOG.BIN $(BUILD)/ntfs-test $(BUILD)/kernel.elf $(BUILD)/report-test $(BUILD)/memory-test $(BUILD)/partition-test $(BUILD)/fat32-test $(BUILD)/recipe-test
	python3 tests/helium-port-test.py
	$(BUILD)/helium-memory-test
	$(BUILD)/helium-thread-test
	$(BUILD)/helium-stream-test
	$(BUILD)/user-image-test $(BUILD)/user-probe.elf
	$(LD) --version
	objdump -p -h $(BUILD)/windows-probe.exe
	od -Ax -tx1 -N 1024 $(BUILD)/windows-probe.exe
	$(BUILD)/user-image-test $(BUILD)/windows-probe.exe windows-pe
	$(BUILD)/user-image-test $(BUILD)/windows-reloc-probe.exe windows-reloc
	objdump -p -h $(BUILD)/windows-import-probe.exe $(BUILD)/ninjaprobe.dll
	$(BUILD)/user-image-test $(BUILD)/windows-import-probe.exe windows-pair $(BUILD)/ninjaprobe.dll
	objdump -p -h $(BUILD)/windows-api-probe.exe $(BUILD)/kernel32.dll
	$(BUILD)/user-image-test $(BUILD)/windows-api-probe.exe windows-api $(BUILD)/kernel32.dll
	objdump -p -h $(BUILD)/windows-lifecycle-probe.exe
	$(BUILD)/user-image-test $(BUILD)/windows-lifecycle-probe.exe windows-lifecycle $(BUILD)/kernel32.dll
	$(BUILD)/user-image-test $(BUILD)/windows-storage-probe.exe windows-disk $(BUILD)/kernel32.dll
	$(BUILD)/user-image-test $(BUILD)/windows-write-probe.exe windows-disk $(BUILD)/kernel32.dll
	$(BUILD)/user-image-test $(BUILD)/windows-driver-probe.sys windows-driver $(BUILD)/ntoskrnl.exe
	$(BUILD)/user-image-test $(BUILD)/windows-dual-fixed.exe windows-dual $(BUILD)/dual/kernel32.dll $(BUILD)/ntdll.dll
	$(BUILD)/user-image-test $(BUILD)/windows-dual-probe.exe windows-dual $(BUILD)/dual/kernel32.dll $(BUILD)/ntdll.dll
	$(BUILD)/ntdriver-abi-test
	$(BUILD)/ntdll-abi-test
	cd third_party/lwip && sha256sum -c SOURCE-SHA256.txt
	cd third_party/bearssl && sha256sum -c SOURCE-SHA256.txt
	$(BUILD)/usb-hub-test
	$(BUILD)/bcm57785-rings-test
	$(BUILD)/bcm57785-control-test
	$(BUILD)/bcm57785-hw-test
	$(BUILD)/bcm57785-reset-test
	$(BUILD)/ar9287-eeprom-test
	$(BUILD)/ar9287-scan-test
	$(BUILD)/ar9287-tx-test
	$(BUILD)/wpa2-test
	$(BUILD)/entropy-test
	$(BUILD)/ninja-tls-test
	$(BUILD)/network-test
	$(BUILD)/rtl8139-test
	$(BUILD)/keyboard-test
	$(BUILD)/desktop-test
	$(BUILD)/browser-test
	$(BUILD)/fatread-test
	$(BUILD)/install-test
	$(BUILD)/console-test
	$(BUILD)/report-test
	$(BUILD)/memory-test
	python3 tests/disk_fixture.py $(BUILD)
	$(BUILD)/partition-test $(BUILD)/mbr-test.raw $(BUILD)/gpt-test.raw
	$(BUILD)/fat32-test
	$(BUILD)/recipe-test
	$(BUILD)/ntfs-test
	$(BUILD)/logstore-test $(BUILD)/NINJALOG.BIN
	$(BUILD)/appstore-test $(BUILD)/NINJAAPP.BIN $(BUILD)/NINJALOG.BIN
	python3 tests/validate-elf.py $(BUILD)/kernel.elf
	python3 tests/validate-isa.py $(BUILD)/kernel.elf
$(BUILD)/ntfs-recipes.stamp: tests/ntfs_recipe.py tests/log_seed.py $(BUILD)/ntfs-image-test | $(BUILD)
	python3 tests/ntfs_recipe.py $(BUILD)
	touch $@
$(BUILD)/boot.nbr: third_party/lwip/NOTICES.txt third_party/openbsd/NOTICES.txt $(BUILD)/NINJAAPP.BIN $(BUILD)/kernel.elf $(BUILD)/NINJALOG.BIN $(BUILD)/install-test tests/make-disk.py tests/boot_recipe.py
	python3 tests/make-disk.py $(BUILD)
	python3 tests/boot_recipe.py $(BUILD)/Ninja-OS-v0.23-dev-virtual-disk.raw $@
	$(BUILD)/install-test $@
iso: $(BUILD)/NINJALOG.BIN $(BUILD)/kernel.elf $(BUILD)/ntfs-recipes.stamp $(BUILD)/boot.nbr
	python3 tests/make-iso.py $(BUILD)/kernel.elf $(BUILD)/Ninja-OS-v0.23-dev.iso normal $(BUILD)/ntfs-small.ntr $(BUILD)/ntfs-acer.ntr $(BUILD)/boot.nbr
panic-iso: $(BUILD)/kernel.elf
	python3 tests/make-iso.py $(BUILD)/kernel.elf $(BUILD)/Ninja-OS-v0.23-dev-panic-test.iso panic-test
clean:
	rm -rf $(BUILD)


# Opt-in: requires the verified prepared Helium/Chromium tree and pinned Clang.
# Never downloads sources or changes the regular kernel/ISO target.
.PHONY: helium-libcxx-test
helium-libcxx-test: $(BUILD)/windows-dual-probe.exe $(BUILD)/dual/kernel32.dll $(BUILD)/ntdll.dll $(BUILD)/windows-driver-probe.sys $(BUILD)/ntoskrnl.exe $(BUILD)/windows-write-probe.exe $(BUILD)/windows-storage-probe.exe $(BUILD)/windows-reloc-probe.exe $(BUILD)/windows-probe.exe $(BUILD)/windows-import-probe.exe $(BUILD)/ninjaprobe.dll $(BUILD)/windows-api-probe.exe $(BUILD)/windows-lifecycle-probe.exe $(BUILD)/kernel32.dll $(BUILD)/user-probe-app.o $(BUILD)/helium-sdk.o $(BUILD)/helium-memory.o $(BUILD)/helium-cxx-runtime.o $(BUILD)/helium-thread.o $(BUILD)/helium-thread-probe.o $(BUILD)/helium-stream.o $(BUILD)/helium-stream-probe.o $(BUILD)/user-image-test $(filter-out $(BUILD)/user-probe.o,$(OBJS))
	python3 $(HELIUM_PORT)/build-libcxx-probe.py "$(HELIUM_LIBCXX_TREE)" "$(HELIUM_CLANGXX)" $(BUILD)/helium-libcxx
	$(CXX) $(HELIUM_SDK_FLAGS) -DNINJA_REAL_LIBCXX_PROBE -c tests/helium-compat-probe.cc -o $(BUILD)/helium-libcxx/compat.o
	$(LD) -m elf_x86_64 -nostdlib --gc-sections -z max-page-size=0x1000 -T tests/user-probe-libcxx.ld -o $(BUILD)/user-probe-libcxx.elf $(filter $(BUILD)/user-probe-app.o $(BUILD)/helium-sdk.o $(BUILD)/helium-memory.o $(BUILD)/helium-cxx-runtime.o $(BUILD)/helium-thread.o $(BUILD)/helium-thread-probe.o $(BUILD)/helium-stream.o $(BUILD)/helium-stream-probe.o,$^) $(BUILD)/helium-libcxx/compat.o $(BUILD)/helium-libcxx/probe.o $(BUILD)/helium-libcxx/algorithm.o $(BUILD)/helium-libcxx/string.o $(BUILD)/helium-libcxx/platform.o $(BUILD)/helium-libcxx/libc-div.o $(BUILD)/helium-libcxx/libc-ldiv.o $(BUILD)/helium-libcxx/libc-lldiv.o $(BUILD)/helium-libcxx/libc-strtol.o $(BUILD)/helium-libcxx/libc-strtoul.o $(BUILD)/helium-libcxx/libc-strtoll.o $(BUILD)/helium-libcxx/libc-strtoull.o $(BUILD)/helium-libcxx/libc-strtof.o $(BUILD)/helium-libcxx/libc-strtod.o $(BUILD)/helium-libcxx/libc-strtold.o
	$(BUILD)/user-image-test $(BUILD)/user-probe-libcxx.elf sdk-rodata
	$(CC) -m64 -ffreestanding -fno-pie -DNINJA_USER_PROBE_FILE='"$(BUILD)/user-probe-libcxx.elf"' -c src/user-probe.S -o $(BUILD)/user-probe-libcxx.o
	$(LD) $(LDFLAGS) -o $(BUILD)/kernel-libcxx.elf $(filter-out $(BUILD)/user-probe.o,$(OBJS)) $(BUILD)/user-probe-libcxx.o
	$(CXX) $(HELIUM_SDK_FLAGS) -DNINJA_MEMORY_HOST_TEST -c $(HELIUM_PORT)/sdk/memory.cc -o $(BUILD)/helium-libcxx/host-memory.o
	$(CXX) $(HELIUM_SDK_FLAGS) -c tests/helium-libcxx-host.cc -o $(BUILD)/helium-libcxx/host.o
	$(LD) -m elf_x86_64 -nostdlib --gc-sections -static -e _start -o $(BUILD)/helium-libcxx/host-test $(BUILD)/helium-libcxx/host.o $(BUILD)/helium-libcxx/host-memory.o $(BUILD)/helium-cxx-runtime.o $(BUILD)/helium-libcxx/probe.o $(BUILD)/helium-libcxx/algorithm.o $(BUILD)/helium-libcxx/string.o $(BUILD)/helium-libcxx/platform.o $(BUILD)/helium-libcxx/libc-div.o $(BUILD)/helium-libcxx/libc-ldiv.o $(BUILD)/helium-libcxx/libc-lldiv.o $(BUILD)/helium-libcxx/libc-strtol.o $(BUILD)/helium-libcxx/libc-strtoul.o $(BUILD)/helium-libcxx/libc-strtoll.o $(BUILD)/helium-libcxx/libc-strtoull.o $(BUILD)/helium-libcxx/libc-strtof.o $(BUILD)/helium-libcxx/libc-strtod.o $(BUILD)/helium-libcxx/libc-strtold.o
	$(BUILD)/helium-libcxx/host-test
	@echo "Genuine libc++ host execution passed (100 iterations; simulated native page service)"
