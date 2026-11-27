import importlib.util
import struct
import unittest
from pathlib import Path


MODULE_PATH = Path(__file__).resolve().parents[1] / "tools" / "extract_elf32_resource.py"
SPEC = importlib.util.spec_from_file_location("extract_elf32_resource", MODULE_PATH)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


def elf32_with_load(payload, vaddr=0x1000, offset=0x100, filesz=None):
    if filesz is None:
        filesz = len(payload)
    ident = b"\x7fELF" + bytes([1, 1, 1]) + bytes(9)
    header = struct.pack(
        "<16sHHIIIIIHHHHHH",
        ident, 2, 40, 1, 0, 52, 0, 0, 52, 32, 1, 0, 0, 0,
    )
    program = struct.pack(
        "<IIIIIIII", 1, offset, vaddr, vaddr, filesz, filesz, 5, 0x1000
    )
    image = bytearray(header + program)
    image.extend(bytes(max(0, offset - len(image))))
    image.extend(payload)
    return bytes(image)


class ExtractElf32ResourceTests(unittest.TestCase):
    def test_extracts_exact_virtual_address_range(self):
        image = elf32_with_load(bytes(range(64)))
        payload, offset, segment_offset, segment_vaddr, segment_size = MODULE.extract(
            image, 0x1010, 7
        )
        self.assertEqual(payload, bytes(range(16, 23)))
        self.assertEqual(offset, 0x110)
        self.assertEqual(segment_offset, 0x100)
        self.assertEqual(segment_vaddr, 0x1000)
        self.assertEqual(segment_size, 64)

    def test_rejects_range_outside_file_backed_segment(self):
        image = elf32_with_load(bytes(32))
        with self.assertRaisesRegex(ValueError, "exactly one PT_LOAD"):
            MODULE.extract(image, 0x101F, 2)

    def test_rejects_resource_beyond_physical_file(self):
        image = elf32_with_load(bytes(8), filesz=64)
        with self.assertRaisesRegex(ValueError, "exceeds file size"):
            MODULE.extract(image, 0x1000, 32)

    def test_rejects_non_elf_and_wrong_encoding(self):
        with self.assertRaisesRegex(ValueError, "not an ELF"):
            MODULE.extract(b"not an ELF", 0, 1)
        image = bytearray(elf32_with_load(bytes(8)))
        image[5] = 2
        with self.assertRaisesRegex(ValueError, "ELF32 little-endian"):
            MODULE.extract(bytes(image), 0x1000, 1)

    def test_rejects_truncated_program_header(self):
        image = bytearray(elf32_with_load(bytes(8))[:60])
        struct.pack_into("<H", image, 44, 2)
        with self.assertRaisesRegex(ValueError, "truncated program-header"):
            MODULE.extract(bytes(image), 0x1000, 1)


if __name__ == "__main__":
    unittest.main()
