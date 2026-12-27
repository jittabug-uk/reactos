CC ?= gcc
LD ?= ld
CFLAGS := -m64 -march=x86-64 -mtune=generic -mno-bmi -mno-bmi2 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -mno-red-zone -mgeneral-regs-only -Wall -Wextra -Werror -O2 -g
LDFLAGS := -m elf_x86_64 -nostdlib -z max-page-size=0x1000 -T src/linker.ld
BUILD := build
OBJS := $(BUILD)/boot.o $(BUILD)/interrupts.o $(BUILD)/kernel.o $(BUILD)/report.o $(BUILD)/console.o $(BUILD)/memory.o $(BUILD)/vm.o $(BUILD)/devices.o $(BUILD)/pci.o $(BUILD)/ata.o $(BUILD)/ahci.o $(BUILD)/partition.o $(BUILD)/volume.o $(BUILD)/fat32.o $(BUILD)/ntfs_recipe.o $(BUILD)/ntfs.o
.PHONY: all test iso panic-iso clean
all: $(BUILD)/kernel.elf
$(BUILD):
	mkdir -p $@
$(BUILD)/%.o: src/%.c src/report.h src/console.h src/memory.h src/devices.h src/pci.h src/ata.h src/ahci.h src/partition.h src/volume.h src/fat32.h src/ntfs_recipe.h src/ntfs.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/%.o: src/%.S | $(BUILD)
	$(CC) -m64 -march=x86-64 -mtune=generic -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/kernel.elf: $(OBJS) src/linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS)
$(BUILD)/report-test: tests/report-test.c src/report.c src/report.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/report-test.c src/report.c -o $@
$(BUILD)/memory-test: tests/memory-test.c src/memory.c src/memory.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/memory-test.c src/memory.c -o $@
$(BUILD)/partition-test: tests/partition-test.c src/partition.c src/partition.h src/volume.h src/fat32.h src/ntfs_recipe.h src/ntfs.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/partition-test.c src/partition.c -o $@
$(BUILD)/fat32-test: tests/fat32-test.c src/fat32.c src/fat32.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/fat32-test.c src/fat32.c src/volume.c -o $@
$(BUILD)/recipe-test: tests/recipe-test.c src/ntfs_recipe.c src/ntfs_recipe.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/recipe-test.c src/ntfs_recipe.c src/volume.c -o $@
$(BUILD)/ntfs-test: tests/ntfs-test.c src/ntfs.c src/ntfs.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/ntfs-test.c src/ntfs.c src/volume.c -o $@
$(BUILD)/ntfs-image-test: tests/ntfs-image-test.c src/ntfs.c src/ntfs.h src/volume.c src/volume.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/ntfs-image-test.c src/ntfs.c src/volume.c -o $@
test: $(BUILD)/ntfs-test $(BUILD)/kernel.elf $(BUILD)/report-test $(BUILD)/memory-test $(BUILD)/partition-test $(BUILD)/fat32-test $(BUILD)/recipe-test
	$(BUILD)/report-test
	$(BUILD)/memory-test
	python3 tests/disk_fixture.py $(BUILD)
	$(BUILD)/partition-test $(BUILD)/mbr-test.raw $(BUILD)/gpt-test.raw
	$(BUILD)/fat32-test
	$(BUILD)/recipe-test
	$(BUILD)/ntfs-test
	python3 tests/validate-elf.py $(BUILD)/kernel.elf
	python3 tests/validate-isa.py $(BUILD)/kernel.elf
$(BUILD)/ntfs-recipes.stamp: tests/ntfs_recipe.py $(BUILD)/ntfs-image-test | $(BUILD)
	python3 tests/ntfs_recipe.py $(BUILD)
	touch $@
iso: $(BUILD)/kernel.elf $(BUILD)/ntfs-recipes.stamp
	python3 tests/make-iso.py $(BUILD)/kernel.elf $(BUILD)/Ninja-OS-v0.7.iso normal $(BUILD)/ntfs-small.ntr $(BUILD)/ntfs-acer.ntr
panic-iso: $(BUILD)/kernel.elf
	python3 tests/make-iso.py $(BUILD)/kernel.elf $(BUILD)/Ninja-OS-v0.7-panic-test.iso panic-test
clean:
	rm -rf $(BUILD)
