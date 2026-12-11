"""Load the historical ELF into a zero-initialized guest RAM image."""
import argparse
import struct
from pathlib import Path

BASE = 0x80200000
RAM_SIZE = 0x10000
REGISTER_BYTES = 32 * 8
HEADER = struct.Struct("<16sHHIQQQIHHHHHH")
PHDR = struct.Struct("<IIQQQQQQ")


def load_elf(data: bytes, ram_size: int = RAM_SIZE) -> bytearray:
    if len(data) < HEADER.size:
        raise ValueError("truncated ELF header")
    ident, kind, arch, version, entry, table, _, _, ehsize, stride, count, *_ = HEADER.unpack_from(data)
    if (ident[:7] != b"\x7fELF\x02\x01\x01" or (kind, arch, version) != (2, 243, 1)
            or ehsize != HEADER.size or entry != BASE):
        raise ValueError("expected a little-endian RV64 executable with entry 0x80200000")
    if stride != PHDR.size or table + count * stride > len(data):
        raise ValueError("invalid program header table")
    image = bytearray(ram_size + REGISTER_BYTES)
    ranges = []
    executable_entry = False
    for i in range(count):
        typ, flags, offset, vaddr, paddr, size, mem, _ = PHDR.unpack_from(data, table + i * stride)
        if typ != 1 or not mem:
            continue
        start = vaddr - BASE
        end = start + mem
        if (paddr != vaddr or not 0 <= start < end <= ram_size or size > mem
                or offset + size > len(data) or any(start < b and a < end for a, b in ranges)):
            raise ValueError("invalid or overlapping guest load segment")
        ranges.append((start, end))
        image[start:start + size] = data[offset:offset + size]
        executable_entry |= start == 0 and size >= 2 and bool(flags & 1)
    if not executable_entry:
        raise ValueError("entry is outside executable file data")
    return image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--ram-kib", type=int, choices=(64, 256), default=64)
    args = parser.parse_args()
    try:
        image = load_elf(args.elf.read_bytes(), args.ram_kib * 1024)
        args.output.write_bytes(image)
    except (OSError, ValueError) as exc:
        parser.exit(1, f"{args.elf}: {exc}\n")


if __name__ == "__main__":
    main()
