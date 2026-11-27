#!/usr/bin/env python3
"""Extract the named OEM HUD message templates from the local apnnavc ELF."""

from __future__ import annotations

import re
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ANALYSIS = ROOT / "analysis" / "20261126-oem-nav-real"
ELF_PATH = ANALYSIS / "apnnavc"
SYMBOLS_PATH = ANALYSIS / "static" / "apnnavc-symbols.txt"
OUTPUT_PATH = ANALYSIS / "static" / "HUD-message-templates-decoded.txt"
START = 0x208BA98
END = 0x208DF68


def section_by_name(image: bytes, wanted: str) -> tuple[int, int, int]:
    if image[:4] != b"\x7fELF" or image[4] != 1 or image[5] != 1:
        raise ValueError("expected a little-endian ELF32 image")
    shoff = struct.unpack_from("<I", image, 32)[0]
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", image, 46)
    sections = []
    for index in range(shnum):
        fields = struct.unpack_from("<IIIIIIIIII", image, shoff + index * shentsize)
        sections.append(fields)
    shstr = sections[shstrndx]
    names = image[shstr[4] : shstr[4] + shstr[5]]
    for fields in sections:
        name_offset, _, _, address, offset, size = fields[:6]
        name = names[name_offset:].split(b"\0", 1)[0].decode("ascii")
        if name == wanted:
            return address, offset, size
    raise KeyError(wanted)


def u16(data: bytes) -> int:
    return int.from_bytes(data, "little")


def main() -> None:
    image = ELF_PATH.read_bytes()
    data_address, data_offset, data_size = section_by_name(image, ".data")
    data = image[data_offset : data_offset + data_size]
    symbols = []
    named_addresses = {}
    pattern = re.compile(
        r"^([0-9a-f]+) l\s+O \.data\s+([0-9a-f]+)\s+(\S+)$"
    )
    for line in SYMBOLS_PATH.read_text().splitlines():
        match = pattern.match(line)
        if not match:
            continue
        address = int(match.group(1), 16)
        size = int(match.group(2), 16)
        name = match.group(3)
        named_addresses[address] = name
        if START <= address < END:
            symbols.append((address, size, name))

    lines = [
        "OEM apnnavc HUD templates; integers in the 16-byte template header are little-endian.",
        "Layout inferred from vGettemplateAddress/vSetSendRequestToQueue:",
        "target=+2, fblock=+4, instance=+5, function=+6, operation=+8, length=+10, payload=+16.",
        "",
    ]
    for address, size, name in symbols:
        relative = address - data_address
        raw = data[relative : relative + size]
        if len(raw) != size:
            raise ValueError(f"short read for {name}")
        length = u16(raw[10:12])
        payload = raw[16 : 16 + length]
        lines.extend(
            [
                f"{name} address=0x{address:08x} size=0x{size:x}",
                f"  target=0x{u16(raw[2:4]):04x} fblock=0x{raw[4]:02x} "
                f"instance=0x{raw[5]:02x} function=0x{u16(raw[6:8]):03x} "
                f"operation={raw[8]} length={length}",
                f"  header={raw[:16].hex()} payload={payload.hex()}",
            ]
        )
    OUTPUT_PATH.write_text("\n".join(lines) + "\n")

    table_address = 0x2090920
    table_size = 0x380
    relative = table_address - data_address
    table = data[relative : relative + table_size]
    table_lines = ["Template IDs used in request.offset8 (pstSendTemplateNoTable):"]
    for template_id in range(table_size // 4):
        pointer = struct.unpack_from("<I", table, template_id * 4)[0]
        name = named_addresses.get(pointer, f"0x{pointer:08x}")
        table_lines.append(f"0x{template_id:02x} {name}")
    table_path = ANALYSIS / "static" / "HUD-template-table.txt"
    table_path.write_text("\n".join(table_lines) + "\n")
    print(f"Decoded {len(symbols)} templates to {OUTPUT_PATH}")
    print(f"Decoded {table_size // 4} template IDs to {table_path}")


if __name__ == "__main__":
    main()
