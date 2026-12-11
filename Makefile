.DEFAULT_GOAL := build

LONG_BIN ?= $(if $(wildcard ../GPT-slop_long/long_bin),../GPT-slop_long/long_bin,long_bin)
QEMU ?= qemu-system-riscv64
ELF := build/boot.elf
compiler := $(shell command -v "$(LONG_BIN)" 2>/dev/null)
compiler_src := $(if $(compiler),$(wildcard $(dir $(realpath $(compiler)))compiler.py))

.PHONY: build run check
build: $(ELF)

$(ELF): boot.long platform/runtime.rs platform/kernel.ld Makefile $(compiler) $(compiler_src)
	@mkdir -p "$(@D)"
	"$(LONG_BIN)" build --target qemu-rv64 --platform-dir platform "$<" -o "$@"

run: $(ELF)
	"$(QEMU)" -machine virt -smp 1 -m 128M -nographic -bios default -kernel "$<"

check:
	"$(LONG_BIN)" check --target qemu-rv64 boot.long
