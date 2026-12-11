.DEFAULT_GOAL := build

LONG_BIN ?= $(if $(wildcard ../GPT-slop_long/long_bin),../GPT-slop_long/long_bin,long_bin)
QEMU ?= qemu-system-riscv64
ELF := build/boot.elf
PLAYER := build/player.elf
CORE := uart.long virtio.long net.long block.long fs.long ipv4.long icmp.long udp.long dns.long command.long vm.long
MEDIA := build/media
AUDIO ?= $(if $(wildcard $(XDG_RUNTIME_DIR)/pipewire-0),pipewire,pa)
MEDIA_FLAGS := -device ramfb -device virtio-rng-device -device virtio-keyboard-device \
    -audiodev $(AUDIO),id=longsound -device virtio-sound-device,streams=1,audiodev=longsound
GTK_FLAGS := -name "GPT-slop_long" -nodefaults -display gtk,show-tabs=on -monitor none -serial vc
VIRT_FLAGS := -machine virt -smp 1 -m 128M -bios default
DISK_FLAGS := -drive if=none,id=longdisk,format=raw,file=longfs.img -device virtio-blk-device,drive=longdisk
NET_FLAGS := -global virtio-mmio.force-legacy=false -netdev user,id=longnet,net=10.0.2.0/24,host=10.0.2.2,dns=10.0.2.3 -device virtio-net-device,netdev=longnet
compiler := $(shell command -v "$(LONG_BIN)" 2>/dev/null)
compiler_src := $(if $(compiler),$(wildcard $(dir $(realpath $(compiler)))compiler.py))

.PHONY: build run tty-window window check
build: $(ELF)

build/kernel.long: $(CORE) console.long boot.long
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

longfs.img:
	python3 -c 'with open("$@", "xb") as disk: disk.truncate(32 * 512)'

run: $(ELF) longfs.img
	"$(QEMU)" $(VIRT_FLAGS) $(NET_FLAGS) $(DISK_FLAGS) -nographic -kernel "$<"

tty-window: $(ELF) longfs.img
	python3 tools/window.py "$(QEMU)" $(VIRT_FLAGS) $(NET_FLAGS) $(DISK_FLAGS) $(GTK_FLAGS) -kernel "$<"

build/player.long: $(CORE) screen.long play.long boot.long
	@mkdir -p "$(@D)"
	cat $^ > "$@"

$(MEDIA)/platform/runtime.rs: platform/runtime.rs media/entry.S platform/guest.rs platform/dma.rs
	@mkdir -p "$(@D)"
	sed '/^\.Lenter:/r media/entry.S' platform/runtime.rs > "$@"
	cat platform/guest.rs platform/dma.rs >> "$@"

$(MEDIA)/platform/abi.json: media/abi.json
	@mkdir -p "$(@D)"
	cp "$<" "$@"

$(MEDIA)/.sources: media/deps.sh
	bash media/deps.sh fetch
	touch "$@"

$(MEDIA)/.ffmpeg: $(MEDIA)/.sources
	bash media/deps.sh ffmpeg
	touch "$@"

$(MEDIA)/.mbedtls: $(MEDIA)/.sources media/tls_config.h
	bash media/deps.sh mbedtls
	touch "$@"

$(MEDIA)/platform/kernel.ld: $(MEDIA)/.ffmpeg $(MEDIA)/.mbedtls $(wildcard media/*.[ch] media/arch/*.h) \
                            media/kernel.ld media/Makefile media/panel.py /etc/ssl/certs/ca-certificates.crt
	$(MAKE) -f media/Makefile link

$(PLAYER): build/player.long build/guest.img $(MEDIA)/platform/runtime.rs $(MEDIA)/platform/kernel.ld \
           $(MEDIA)/platform/abi.json Makefile $(compiler) $(compiler_src)
	LONG_GUEST_IMAGE="$(abspath build/guest.img)" "$(LONG_BIN)" build --target qemu-rv64 --rv64gc --platform-dir $(MEDIA)/platform "$<" -o "$@"

.PHONY: player
player: $(PLAYER)

window: $(PLAYER) longfs.img
	python3 tools/window.py "$(QEMU)" -machine virt -smp 1 -m 512M -bios default $(NET_FLAGS) $(DISK_FLAGS) $(MEDIA_FLAGS) \
		$(GTK_FLAGS) -kernel "$<"

check: build/kernel.long build/middle.long build/player.long
	"$(LONG_BIN)" check --target qemu-rv64 "$<"
	"$(LONG_BIN)" check --target qemu-rv64 build/middle.long
	"$(LONG_BIN)" check --target qemu-rv64 --platform-dir media build/player.long

# Keep the persistent disk, cross toolchain and third-party libraries with their stamps.
.PHONY: clean
clean:
	$(RM) build/boot.elf build/player.elf build/middle.elf build/leaf.img build/guest.img
	$(RM) build/kernel.long build/middle.long build/player.long build/platform/runtime.rs build/platform/kernel.ld
	$(RM) build/media/*.o build/media/*.d build/media/panels.bin
	$(RM) build/media/platform/runtime.rs build/media/platform/abi.json build/media/platform/kernel.ld
