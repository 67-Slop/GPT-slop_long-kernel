"""Pack a BMP lookup table and 32x32 grayscale tiles for the guest console."""
from pathlib import Path
from struct import pack
from subprocess import check_output
import sys

from PIL import Image, ImageDraw, ImageFont


def face(name: str, size: int) -> ImageFont.FreeTypeFont:
    path, index = check_output(
        ["fc-match", "-f", "%{file}\\n%{index}", name], text=True
    ).splitlines()
    return ImageFont.truetype(path, size, int(index), layout_engine=ImageFont.Layout.BASIC)


def main(dest: Path) -> None:
    mono = face("DejaVu Sans Mono", 26)
    cjk = face("Noto Sans CJK SC:lang=zh-cn", 32)
    lookup = [0] * 65536
    tiles = bytearray()
    ranges = [(0x25A1, 0x25A2), (32, 127), (0x400, 0x500), (0x2000, 0x2070),
              (0x3000, 0x3040), (0x4E00, 0xA000), (0xFF01, 0xFF61)]
    tile = Image.new("L", (32, 32))
    draw = ImageDraw.Draw(tile)
    for start, end in ranges:
        for code in range(start, end):
            lookup[code] = len(tiles) // 256
            tile.paste(0, (0, 0, 32, 32))
            cyrillic = 0x400 <= code < 0x500
            draw.text((8 if cyrillic else 0, 26 if code < 128 or cyrillic else 28), chr(code), 255,
                      font=mono if code < 128 or cyrillic else cjk, anchor="ls")
            pixels = tile.tobytes()
            for a, b, c, d in zip(*[iter(pixels)] * 4):
                tiles.append((a >> 6) | ((b >> 6) << 2) | ((c >> 6) << 4) | (d & 192))
    dest.write_bytes(pack("<65536H", *lookup) + tiles)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
