#!/usr/bin/env python3
"""List Linux ARM ELF core per-thread status and signal metadata, read-only."""

import argparse
import struct

from core_link_map import Elf32

PT_NOTE = 4
NT_PRSTATUS = 1
NT_SIGINFO = 0x53494749


def align4(value):
    return (value + 3) & ~3


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("core")
    args = parser.parse_args()
    elf = Elf32(args.core)
    for segment in elf.programs(PT_NOTE):
        data = elf.data[segment["offset"]:segment["offset"] + segment["filesz"]]
        offset = 0
        while offset + 12 <= len(data):
            namesz, descsz, kind = struct.unpack_from("<III", data, offset)
            name_start = offset + 12
            desc_start = align4(name_start + namesz)
            desc_end = desc_start + descsz
            if desc_end > len(data):
                raise ValueError("truncated ELF note")
            desc = data[desc_start:desc_end]
            if kind == NT_PRSTATUS and len(desc) >= 148:
                cursig = struct.unpack_from("<H", desc, 12)[0]
                pid, ppid, pgrp, sid = struct.unpack_from("<IIII", desc, 24)
                sp, lr, pc, cpsr = struct.unpack_from("<IIII", desc, 124)
                print("thread pid=%d ppid=%d pgrp=%d sid=%d signal=%d "
                      "pc=0x%08x lr=0x%08x sp=0x%08x cpsr=0x%08x" %
                      (pid, ppid, pgrp, sid, cursig, pc, lr, sp, cpsr))
            elif kind == NT_SIGINFO and len(desc) >= 16:
                signo, error, code, address = struct.unpack_from("<iiII", desc, 0)
                print("siginfo signo=%d errno=%d code=%d address=0x%08x" %
                      (signo, error, code, address))
            offset = desc_end


if __name__ == "__main__":
    main()
