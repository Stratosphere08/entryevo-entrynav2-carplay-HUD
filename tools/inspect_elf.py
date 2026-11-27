#!/usr/bin/env python3
"""Static ELF/ABI report and preload guards; never executes the target file."""

import argparse
import hashlib
import struct
from pathlib import Path

PT_LOAD = 1
PT_DYNAMIC = 2
PT_INTERP = 3
SHT_DYNSYM = 11
DT_NULL = 0
DT_NEEDED = 1
DT_STRTAB = 5
DT_VERNEED = 0x6FFFFFFE
DT_VERNEEDNUM = 0x6FFFFFFF
EXPECTED_PRELOAD_EXPORTS = {
    "CinemoCreateIAP",
    "_ZNK14NmeIAP2Message6EncodeER8NmeArrayIhE",
    "_ZN14NmeIAP2Message6DecodeEPKhi",
}
EXPECTED_PRELOAD_NEEDED = {
    "libc.so.6",
    "ld-linux-armhf.so.3",
    "libpthread.so.0",
    "libdl.so.2",
    "librt.so.1",
}


def cstring(data, offset):
    if not 0 <= offset < len(data):
        return "<invalid>"
    end = data.find(b"\0", offset)
    if end < 0:
        return "<unterminated>"
    return data[offset:end].decode("utf-8", "replace")


def version_number(version):
    try:
        return tuple(int(piece) for piece in version.split("."))
    except ValueError:
        return (0,)


def inspect(path, require_preload=False):
    data = Path(path).read_bytes()
    if len(data) < 52 or data[:4] != b"\x7fELF":
        raise ValueError("not ELF")
    elf_class, endian = data[4], data[5]
    if elf_class not in (1, 2) or endian not in (1, 2):
        raise ValueError("unsupported ELF encoding")
    prefix = "<" if endian == 1 else ">"
    is32 = elf_class == 1
    header_fmt = prefix + ("HHIIIIIHHHHHH" if is32 else "HHIQQQIHHHHHH")
    header = struct.unpack_from(header_fmt, data, 16)
    machine, phoff, shoff = header[1], header[4], header[5]
    phentsize, phnum = header[8], header[9]
    shentsize, shnum, shstrndx = header[10], header[11], header[12]
    machine_name = {3: "x86", 40: "ARM", 62: "x86_64", 183: "AArch64"}.get(machine, str(machine))

    loads, interpreter, dynamics = [], None, []
    ph_fmt = prefix + ("IIIIIIII" if is32 else "IIQQQQQQ")
    for index in range(phnum):
        off = phoff + index * phentsize
        ph = struct.unpack_from(ph_fmt, data, off)
        p_type, p_offset, p_vaddr, p_filesz = ph[0], ph[1], ph[2], ph[5]
        if p_type == PT_LOAD:
            loads.append((p_vaddr, p_offset, p_filesz))
        elif p_type == PT_INTERP:
            interpreter = cstring(data, p_offset)
        elif p_type == PT_DYNAMIC:
            dynamics.append((p_offset, p_filesz))

    def vaddr_offset(address):
        for vaddr, offset, size in loads:
            if vaddr <= address < vaddr + size:
                return offset + address - vaddr
        raise ValueError(f"unmapped virtual address 0x{address:x}")

    sections = []
    sh_fmt = prefix + ("IIIIIIIIII" if is32 else "IIQQQQIIQQ")
    for index in range(shnum):
        sections.append(struct.unpack_from(sh_fmt, data, shoff + index * shentsize))
    names_offset = sections[shstrndx][4] if sections and shstrndx < len(sections) else 0

    def section_name(section):
        return cstring(data, names_offset + section[0])

    needed_offsets, versions = [], []
    dyn_fmt = prefix + ("iI" if is32 else "qQ")
    dyn_size = struct.calcsize(dyn_fmt)
    needed = []
    for offset, size in dynamics:
        entries = {}
        for pos in range(offset, offset + size, dyn_size):
            tag, value = struct.unpack_from(dyn_fmt, data, pos)
            if tag == DT_NULL:
                break
            entries.setdefault(tag, []).append(value)
            if tag == DT_NEEDED:
                needed_offsets.append(value)
        if DT_STRTAB not in entries:
            break
        strings = vaddr_offset(entries[DT_STRTAB][0])
        needed = [cstring(data, strings + item) for item in needed_offsets]
        if DT_VERNEED in entries:
            verneed = vaddr_offset(entries[DT_VERNEED][0])
            count = entries.get(DT_VERNEEDNUM, [0])[0]
            current = verneed
            for _ in range(count):
                _, auxiliary_count, library_offset, auxiliary, following = struct.unpack_from(
                    prefix + "HHIII", data, current
                )
                library = cstring(data, strings + library_offset)
                aux = current + auxiliary
                for _ in range(auxiliary_count):
                    _, _, version, name_offset, next_aux = struct.unpack_from(
                        prefix + "IHHII", data, aux
                    )
                    versions.append((library, cstring(data, strings + name_offset), version & 0x7FFF))
                    if not next_aux:
                        break
                    aux += next_aux
                if not following:
                    break
                current += following
        break

    exports, undefined = set(), set()
    symbol_fmt = prefix + ("IIIBBH" if is32 else "IBBHQQ")
    symbol_size = struct.calcsize(symbol_fmt)
    for section in sections:
        if section[1] != SHT_DYNSYM or section[6] >= len(sections):
            continue
        _, _, _, _, offset, size, link, _, _, entry_size = section
        strings = sections[link][4]
        stride = entry_size or symbol_size
        if stride < symbol_size:
            raise ValueError("invalid dynamic symbol entry size")
        for pos in range(offset, offset + size, stride):
            fields = struct.unpack_from(symbol_fmt, data, pos)
            if is32:
                name_offset, _, _, info, other, shndx = fields
            else:
                name_offset, info, other, shndx, _, _ = fields
            name = cstring(data, strings + name_offset)
            if not name:
                continue
            binding = info >> 4
            symbol_type = info & 0xF
            visibility = other & 0x3
            if binding not in (1, 2) or symbol_type in (3, 4) or visibility not in (0, 1):
                continue
            if shndx == 0:
                undefined.add(name)
            else:
                exports.add(name)

    constructor_sections = {}
    for section in sections:
        name = section_name(section)
        if name in (".preinit_array", ".init_array", ".ctors") and section[5]:
            constructor_sections[name] = section[5]

    print(f"path={path}")
    print(f"sha256={hashlib.sha256(data).hexdigest()}")
    print(f"class=ELF{32 if is32 else 64} endian={'little' if endian == 1 else 'big'} machine={machine_name}")
    print(f"interpreter={interpreter or '<none>'}")
    for library in needed:
        print(f"needed={library}")
    for library, version, index in sorted(set(versions)):
        print(f"version={library}:{version} (index {index})")
    for name in sorted(exports):
        print(f"export={name}")
    for name in sorted(undefined):
        print(f"undefined={name}")
    for name, size in sorted(constructor_sections.items()):
        print(f"constructors={name}:size={size}")
    if not constructor_sections:
        print("constructors=<none>")

    if require_preload:
        errors = []
        if not is32 or endian != 1 or machine != 40:
            errors.append("preload target is not ELF32 little-endian ARM")
        actual_exports = {name for name in exports if name != "ENTRYEVO_GUIDANCE_0.1"}
        if actual_exports != EXPECTED_PRELOAD_EXPORTS:
            errors.append(f"unexpected preload exports: {sorted(actual_exports)}")
        if set(needed) != EXPECTED_PRELOAD_NEEDED:
            errors.append(f"unexpected dependencies: {sorted(needed)}")
        excessive = [(lib, ver) for lib, ver, _ in versions
                     if ver.startswith("GLIBC_") and version_number(ver[6:]) > (2, 15)]
        if excessive:
            errors.append(f"symbols require post-2.15 glibc: {excessive}")
        if constructor_sections:
            errors.append(f"global constructors present: {constructor_sections}")
        if errors:
            raise ValueError("; ".join(errors))
        print("preload_guard=PASS")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--require-preload", action="store_true")
    parser.add_argument("files", nargs="+")
    args = parser.parse_args()
    for index, path in enumerate(args.files):
        if index:
            print()
        inspect(path, require_preload=args.require_preload)


if __name__ == "__main__":
    main()
