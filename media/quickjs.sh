#!/usr/bin/env bash
set -euo pipefail
dir=$1
archive=$dir.tar.xz
mkdir -p "$dir"
if [[ ! -f $archive ]]; then
    curl -fL --retry 3 https://bellard.org/quickjs/quickjs-2025-09-13-2.tar.xz -o "$archive.part"
    mv "$archive.part" "$archive"
fi
echo "996c6b5018fc955ad4d06426d0e9cb713685a00c825aa5c0418bd53f7df8b0b4  $archive" | sha256sum -c -
tar -xJf "$archive" --strip-components=1 -C "$dir"
# Single hart, no pthreads. The guest clock uses UTC. Keep QuickJS stack checks.
sed -i -e '/^#define CONFIG_ATOMICS$/d' -e 's/res = -tm.tm_gmtoff \/ 60;/res = 0;/' "$dir/quickjs.c"
touch "$dir/.ready"
