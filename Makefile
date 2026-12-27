CC ?= gcc
LD ?= ld
CFLAGS := -m64 -march=x86-64 -mtune=generic -mno-bmi -mno-bmi2 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -mno-red-zone -mgeneral-regs-only -Wall -Wextra -Werror -O2 -g
LDFLAGS := -m elf_x86_64 -nostdlib -z max-page-size=0x1000 -T src/linker.ld
BUILD := build
OBJS := $(BUILD)/boot.o $(BUILD)/interrupts.o $(BUILD)/kernel.o $(BUILD)/report.o $(BUILD)/console.o
.PHONY: all test iso panic-iso clean
all: $(BUILD)/kernel.elf
$(BUILD):
	mkdir -p $@
$(BUILD)/%.o: src/%.c src/report.h src/console.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/%.o: src/%.S | $(BUILD)
	$(CC) -m64 -march=x86-64 -mtune=generic -ffreestanding -fno-pie -c $< -o $@
$(BUILD)/kernel.elf: $(OBJS) src/linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS)
$(BUILD)/report-test: tests/report-test.c src/report.c src/report.h | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,bounds -Isrc tests/report-test.c src/report.c -o $@
test: $(BUILD)/kernel.elf $(BUILD)/report-test
	$(BUILD)/report-test
	python3 tests/validate-elf.py $(BUILD)/kernel.elf
	python3 tests/validate-isa.py $(BUILD)/kernel.elf
iso: $(BUILD)/kernel.elf
	python3 tests/make-iso.py $(BUILD)/kernel.elf $(BUILD)/Ninja-OS-v0.1.iso normal
panic-iso: $(BUILD)/kernel.elf
	python3 tests/make-iso.py $(BUILD)/kernel.elf $(BUILD)/Ninja-OS-v0.1-panic-test.iso panic-test
clean:
	rm -rf $(BUILD)
