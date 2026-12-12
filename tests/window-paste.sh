#!/usr/bin/env bash
# Requires build/boot.elf, build/window-paste.so, xvfb, xauth, xclip and xdotool.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
cd "$temp"

# Keep the user's clipboard and keyboard outside the test display.
xvfb-run -a -s '-screen 0 1600x1000x24' bash -s "$root" <<'TEST'
set -euo pipefail
GDK_BACKEND=x11 GTK_MODULES="$1/build/window-paste.so" qemu-system-riscv64 \
    -machine virt -m 512M -bios default -nodefaults -display gtk,show-tabs=on \
    -monitor none -chardev vc,id=con,logfile=serial.log -serial chardev:con \
    -global virtio-mmio.force-legacy=false -device ramfb -device virtio-keyboard-device \
    -device virtio-tablet-device -kernel "$1/build/boot.elf" &
pid=$!
trap 'kill "$pid" 2>/dev/null || true; wait "$pid" || true' EXIT

wait_for() {
    for _ in {1..100}; do
        if grep -aFq "$1" serial.log 2>/dev/null; then return; fi
        kill -0 "$pid"
        sleep .05
    done
    tail -c 600 serial.log
    exit 1
}

paste() {
    local expected="nontty> ${3:-$2}"
    printf '%s' "$2" | xclip -selection clipboard 2>/dev/null
    xdotool key --delay 40 "$1"
    wait_for "$expected"
    sleep .1
    # A newline or a duplicate key would leave extra bytes after the expected input.
    printf '%s' "$expected" > expected
    tail -c "$(wc -c < expected)" serial.log | cmp expected -
    xdotool key Return
    sleep .2
}

wait_for 'nontty> '
xdotool search --onlyvisible --name QEMU windowfocus
paste ctrl+v $'status\r\nshutdown' status
wait_for '[终端] nontty + ramfb'
paste ctrl+shift+v '中文+https://example.org/?a=1&b=2'
xdotool key --delay 50 ctrl+alt+2 Return
sleep .2
paste ctrl+v help
wait_for '[窗口]'
TEST
