#!/usr/bin/env bash
set -euo pipefail
file=$1
mkdir -p "$(dirname "$file")"
trap 'rm -f "$file.part"' EXIT
curl --fail --retry 3 -L https://raw.githubusercontent.com/nothings/stb/f0569113c93ad095470c54bf34a17b36646bbbb5/stb_image.h -o "$file.part"
echo "594c2fe35d49488b4382dbfaec8f98366defca819d916ac95becf3e75f4200b3  $file.part" | sha256sum -c -
mv "$file.part" "$file"
