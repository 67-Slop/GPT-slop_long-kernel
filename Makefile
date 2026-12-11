.DEFAULT_GOAL := build

LONG_BIN ?= $(if $(wildcard ../GPT-slop_long/long_bin),../GPT-slop_long/long_bin,long_bin)
QEMU ?= qemu-system-riscv64
ELF := build/boot.elf
VIRT_FLAGS := -machine virt -smp 1 -m 128M -bios default
compiler := $(shell command -v "$(LONG_BIN)" 2>/dev/null)
compiler_src := $(if $(compiler),$(wildcard $(dir $(realpath $(compiler)))compiler.py))

.PHONY: build run window check
build: $(ELF)

$(ELF): boot.long platform/runtime.rs platform/kernel.ld Makefile $(compiler) $(compiler_src)
	@mkdir -p "$(@D)"
	"$(LONG_BIN)" build --target qemu-rv64 --platform-dir platform "$<" -o "$@"

run: $(ELF)
	"$(QEMU)" $(VIRT_FLAGS) -nographic -kernel "$<"

window: $(ELF)
	"$(QEMU)" $(VIRT_FLAGS) -name "GPT-slop_long - ttyS0" -nodefaults \
		-display gtk,show-tabs=off -monitor none -serial vc -kernel "$<"

check:
	"$(LONG_BIN)" check --target qemu-rv64 boot.long
