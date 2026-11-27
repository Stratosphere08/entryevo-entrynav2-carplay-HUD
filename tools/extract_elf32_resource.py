#!/usr/bin/env python3
"""Extract a file-backed ELF32 little-endian resource by virtual address."""

import argparse
import hashlib
import struct
from pathlib import Path


def integer(value):
    return int(value, 0)


def extract(elf, start, size):
    if len(elf) < 52 or elf[:4] != b"\x7fELF":
        raise ValueError("not an ELF file")
    if elf[4] != 1 or elf[5] != 1 or elf[6] != 1:
        raise ValueError("requires ELF32 little-endian version 1")
    if size < 0:
        raise ValueError("size must not be negative")
    end = start + size
    if end < start:
        raise ValueError("resource range overflows")

    header = struct.unpack_from("<16sHHIIIIIHHHHHH", elf, 0)
    phoff, phentsize, phnum = header[5], header[9], header[10]
    if phentsize < 32:
        raise ValueError("invalid program-header size")
    table_end = phoff + phentsize * phnum
    if table_end > len(elf):
        raise ValueError("truncated program-header table")

    matches = []
    for index in range(phnum):
        offset = phoff + index * phentsize
        fields = struct.unpack_from("<IIIIIIII", elf, offset)
        p_type, p_offset, p_vaddr, _, p_filesz, _, _, _ = fields
        if p_type != 1:  # PT_LOAD
            continue
        segment_end = p_vaddr + p_filesz
        if p_vaddr <= start and end <= segment_end:
            matches.append((p_offset + start - p_vaddr, p_offset, p_vaddr, p_filesz))
    if len(matches) != 1:
        raise ValueError(f"resource must map to exactly one PT_LOAD segment, found {len(matches)}")
    file_offset, segment_offset, segment_vaddr, segment_size = matches[0]
    if file_offset + size > len(elf):
        raise ValueError("resource exceeds file size")
    payload = elf[file_offset:file_offset + size]
    return payload, file_offset, segment_offset, segment_vaddr, segment_size


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--start", required=True, type=integer, help="resource virtual address")
    parser.add_argument("--size", required=True, type=integer, help="resource size in bytes")
    args = parser.parse_args()
    payload, offset, segment_offset, segment_vaddr, segment_size = extract(
        args.elf.read_bytes(), args.start, args.size
    )
    if args.output.exists():
        raise ValueError("refusing to overwrite an existing output")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(payload)
    print(f"resourceSize={len(payload)}")
    print(f"fileOffset=0x{offset:x}")
    print(f"segmentFileOffset=0x{segment_offset:x}")
    print(f"segmentVirtualAddress=0x{segment_vaddr:x}")
    print(f"segmentFileSize=0x{segment_size:x}")
    print(f"sha256={hashlib.sha256(payload).hexdigest()}")


if __name__ == "__main__":
    main()
