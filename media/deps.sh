#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
base=$PWD/build/media
src=$base/src
mkdir -p "$src"

fetch() {
    local name=$1 url=$2 sha=$3
    if [[ ! -f $name ]]; then
        curl --fail --retry 3 -L "$url" -o "$name.part"
        mv "$name.part" "$name"
    fi
    echo "$sha  $name" | sha256sum -c -
}

prepare() {
    if ! command -v riscv64-unknown-elf-gcc >/dev/null || [[ ! -f /usr/lib/picolibc/riscv64-unknown-elf/lib/libc.a ]]; then
        local cross=$PWD/build/cross
        mkdir -p "$cross"
        if [[ ! -e $cross/.ready ]]; then
            (cd "$cross"
             apt-get download gcc-riscv64-unknown-elf binutils-riscv64-unknown-elf picolibc-riscv64-unknown-elf
             for pkg in *.deb; do dpkg-deb -x "$pkg" root; done
             touch .ready)
        fi
    fi
    (cd "$src"
     fetch ffmpeg-8.1.4.tar.xz https://ffmpeg.org/releases/ffmpeg-8.1.4.tar.xz 8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac
     fetch mbedtls-3.6.8.tar.bz2 https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2 bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
     fetch STABLE-2_2_1_RELEASE https://codeload.github.com/lwip-tcpip/lwip/tar.gz/refs/tags/STABLE-2_2_1_RELEASE ce0b7461c0ad9602c376f0bf07c5eb7253b48c7bf66f011c6bf3e2a96731c539
     fetch jsmn.h https://raw.githubusercontent.com/zserge/jsmn/v1.1.0/jsmn.h 1ed6154dedf009212a08a397e9c4ed50a0ce31d5a8301bb294e137ae3188c13b
     tar xf ffmpeg-8.1.4.tar.xz
     tar xf mbedtls-3.6.8.tar.bz2
     tar xf STABLE-2_2_1_RELEASE)
}

if [[ $1 == fetch ]]; then prepare; exit; fi
prefix=/usr
if [[ -d $PWD/build/cross/root/usr ]]; then
    prefix=$PWD/build/cross/root/usr
fi
export PATH=$prefix/bin:$PATH
pico=$prefix/lib/picolibc/riscv64-unknown-elf
flags="-march=rv64gc -mabi=lp64d -mcmodel=medany -O3 -ffunction-sections -fdata-sections -isystem $pico/include"
jobs=${JOBS:-$(nproc)}
case $1 in
    ffmpeg)
        cd "$src/ffmpeg-8.1.4"
        ./configure --enable-cross-compile --arch=riscv64 --target-os=none \
            --cross-prefix=riscv64-unknown-elf- --disable-autodetect --disable-everything \
            --disable-network --disable-programs --disable-doc --disable-debug --disable-asm \
            --disable-pthreads --disable-avdevice --disable-avfilter --disable-swscale \
            --enable-demuxer=mov --enable-decoder=h264,aac --enable-parser=h264,aac \
            --extra-cflags="$flags" --extra-ldflags="-nostdlib -L$pico/lib -Wl,--gc-sections,-e,main,--defsym=__heap_start=0x400000,--defsym=__heap_end=0x500000" --extra-libs="-lc -lgcc" \
            --disable-shared --enable-static --disable-iconv
        make -j"$jobs"
        ;;
    mbedtls)
        make -C "$src/mbedtls-3.6.8/library" -j"$jobs" CC=riscv64-unknown-elf-gcc AR=riscv64-unknown-elf-ar \
            CFLAGS="$flags -I$PWD/media -DMBEDTLS_USER_CONFIG_FILE='\"tls_config.h\"'"
        ;;
esac
