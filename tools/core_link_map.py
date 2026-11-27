#!/usr/bin/env python3
"""Read the ELF32 dynamic loader link_map chain from a local core dump.

This is an offline forensic helper. It only reads the specified executable and
core; it never connects to a vehicle. Paths printed by this tool may identify
factory binaries, so keep its output in the private analysis directory.
"""

import argparse
import struct
from pathlib import Path

PT_LOAD = 1
PT_DYNAMIC = 2
DT_NULL = 0
DT_DEBUG = 21


def unpack32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


class Elf32:
    def __init__(self, path):
        self.path = Path(path)
        self.data = self.path.read_bytes()
        if len(self.data) < 52 or self.data[:4] != b"\x7fELF":
            raise ValueError("not an ELF file: %s" % self.path)
        ident = self.data[:16]
        if ident[4] != 1 or ident[5] != 1:
            raise ValueError("only ELF32 little-endian files are supported")
        fields = struct.unpack_from("<HHIIIIIHHHHHH", self.data, 16)
        if fields[8] != 32:
            raise ValueError("unexpected ELF32 program-header size")
        self.program_offset = fields[4]
        self.program_count = fields[9]
        if self.program_offset + self.program_count * 32 > len(self.data):
            raise ValueError("truncated ELF program headers")

    def programs(self, kind):
        for index in range(self.program_count):
            values = struct.unpack_from(
                "<IIIIIIII", self.data, self.program_offset + index * 32)
            if values[0] == kind:
                yield {
                    "type": values[0], "offset": values[1], "vaddr": values[2],
                    "filesz": values[4], "memsz": values[5], "flags": values[6],
                }


class CoreMemory:
    def __init__(self, path):
        self.elf = Elf32(path)
        self.segments = list(self.elf.programs(PT_LOAD))

    def read(self, address, size):
        for segment in self.segments:
            start = segment["vaddr"]
            end = start + segment["filesz"]
            if start <= address and address + size <= end:
                offset = segment["offset"] + address - start
                return self.elf.data[offset:offset + size]
        raise ValueError("core does not contain 0x%x..0x%x" %
                         (address, address + size))

    def u32(self, address):
        return unpack32(self.read(address, 4), 0)

    def cstring(self, address, limit=4096):
        result = bytearray()
        for offset in range(limit):
            byte = self.read(address + offset, 1)[0]
            if byte == 0:
                return result.decode("utf-8", "replace")
            result.append(byte)
        raise ValueError("unterminated core string at 0x%x" % address)


def link_maps(core_path, executable_path, executable_base, max_modules=512):
    core = CoreMemory(core_path)
    executable = Elf32(executable_path)
    dynamics = list(executable.programs(PT_DYNAMIC))
    if len(dynamics) != 1:
        raise ValueError("executable must have exactly one PT_DYNAMIC segment")
    dynamic = dynamics[0]
    debug_address = None
    for offset in range(0, dynamic["filesz"], 8):
        runtime = executable_base + dynamic["vaddr"] + offset
        tag, value = struct.unpack("<II", core.read(runtime, 8))
        if tag == DT_DEBUG:
            debug_address = value
        if tag == DT_NULL:
            break
    if not debug_address:
        raise ValueError("DT_DEBUG is missing or null in the core")

    link_map = core.u32(debug_address + 4)
    loader_base = core.u32(debug_address + 16)
    modules = []
    visited = set()
    while link_map:
        if link_map in visited:
            raise ValueError("cycle in dynamic loader link_map chain")
        visited.add(link_map)
        if len(modules) >= max_modules:
            raise ValueError("link_map chain exceeds safety bound")
        raw = core.read(link_map, 20)
        base, name_pointer, dynamic_pointer, next_pointer, previous = \
            struct.unpack("<IIIII", raw)
        try:
            name = core.cstring(name_pointer) if name_pointer else ""
        except ValueError:
            name = "<name-page-not-in-core>"
        modules.append({
            "base": base, "name": name, "dynamic": dynamic_pointer,
            "link_map": link_map, "previous": previous,
        })
        link_map = next_pointer
    return loader_base, modules


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("core")
    parser.add_argument("executable")
    parser.add_argument("executable_base", type=lambda value: int(value, 0))
    parser.add_argument("--address", action="append", default=[],
                        help="also print the module containing this address")
    args = parser.parse_args()
    loader_base, modules = link_maps(
        args.core, args.executable, args.executable_base)
    print("loader_base=0x%08x modules=%d" % (loader_base, len(modules)))
    for module in modules:
        print("base=0x%08x link_map=0x%08x name=%s" %
              (module["base"], module["link_map"], module["name"]))
    for text in args.address:
        address = int(text, 0)
        candidates = [module for module in modules if module["base"] <= address]
        if not candidates:
            print("address=0x%08x module=none" % address)
            continue
        module = max(candidates, key=lambda item: item["base"])
        print("address=0x%08x module=%s offset=0x%x" %
              (address, module["name"], address - module["base"]))


if __name__ == "__main__":
    main()
