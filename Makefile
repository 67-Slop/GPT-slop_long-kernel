.DEFAULT_GOAL := build

LONG_BIN ?= $(if $(wildcard ../GPT-slop_long/long_bin),../GPT-slop_long/long_bin,long_bin)
QEMU ?= qemu-system-riscv64
ELF := build/boot.elf
VIRT_FLAGS := -machine virt -smp 1 -m 128M -bios default
NET_FLAGS := -global virtio-mmio.force-legacy=false -netdev user,id=longnet,net=10.0.2.0/24,host=10.0.2.2,dns=10.0.2.3 -device virtio-net-device,netdev=longnet
compiler := $(shell command -v "$(LONG_BIN)" 2>/dev/null)
compiler_src := $(if $(compiler),$(wildcard $(dir $(realpath $(compiler)))compiler.py))

.PHONY: build run window check
build: $(ELF)

build/kernel.long: uart.long net.long ipv4.long icmp.long udp.long dns.long command.long vm.long boot.long
	@mkdir -p "$(@D)"
	cat $^ > "$@"

build/middle.long: uart.long command.long vm.long guest/middle.long
	@mkdir -p "$(@D)"
	cat $^ > "$@"

build/leaf.img: guest/first-boot.elf tools/embed_guest.py
	@mkdir -p "$(@D)"
	python3 tools/embed_guest.py "$<" "$@"

build/middle.elf: build/middle.long build/leaf.img build/platform/runtime.rs build/platform/kernel.ld Makefile $(compiler) $(compiler_src)
	LONG_GUEST_IMAGE="$(abspath build/leaf.img)" "$(LONG_BIN)" build --target qemu-rv64 --rv64i --platform-dir build/platform "$<" -o "$@"

build/guest.img: build/middle.elf tools/embed_guest.py
	@mkdir -p "$(@D)"
	python3 tools/embed_guest.py --ram-kib 256 "$<" "$@"

build/platform/runtime.rs: platform/runtime.rs platform/guest.rs platform/dma.rs
	@mkdir -p "$(@D)"
	cat $^ > "$@"

build/platform/kernel.ld: platform/kernel.ld
	@mkdir -p "$(@D)"
	cp "$<" "$@"

$(ELF): build/kernel.long build/guest.img build/platform/runtime.rs build/platform/kernel.ld Makefile $(compiler) $(compiler_src)
	@mkdir -p "$(@D)"
	LONG_GUEST_IMAGE="$(abspath build/guest.img)" "$(LONG_BIN)" build --target qemu-rv64 --platform-dir build/platform "$<" -o "$@"

run: $(ELF)
	"$(QEMU)" $(VIRT_FLAGS) $(NET_FLAGS) -nographic -kernel "$<"

window: $(ELF)
	python3 tools/window.py "$(QEMU)" $(VIRT_FLAGS) $(NET_FLAGS) -name "GPT-slop_long - ttyS0" -nodefaults \
		-display gtk,show-tabs=off -monitor none -serial vc -kernel "$<"

check: build/kernel.long build/middle.long
	"$(LONG_BIN)" check --target qemu-rv64 "$<"
	"$(LONG_BIN)" check --target qemu-rv64 build/middle.long
