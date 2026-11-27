#!/usr/bin/env python3
"""Create a redacted copy of a survey without modifying the original."""

import argparse
import re
from pathlib import Path

PATTERNS = [
    (
        "credential",
        re.compile(r"(?i)\b(psk|password|passwd|secret)(\s*[=:]\s*)([^\s]+)"),
        lambda m: m.group(1) + m.group(2) + "<REDACTED_CREDENTIAL>",
    ),
    (
        "wifi-name",
        re.compile(r"(?i)\b(ssid)(\s*[=:]\s*)([^\s]+)"),
        lambda m: m.group(1) + m.group(2) + "<REDACTED_SSID>",
    ),
    (
        "bmw-vin",
        re.compile(r"\b(?:WBA|WBY|WBS|WMW|WMZ|WME|WMD)[A-Z0-9]{14}\b"),
        "<REDACTED_VIN>",
    ),
    (
        "mac-address",
        re.compile(r"\b(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}\b"),
        "<REDACTED_MAC>",
    ),
]


def redact(text: str):
    counts = {}
    for name, pattern, replacement in PATTERNS:
        text, count = pattern.subn(replacement, text)
        counts[name] = count
    return text, counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path, nargs="?")
    args = parser.parse_args()
    output = args.output
    if output is None:
        output = args.input.with_name(args.input.stem + ".redacted.txt")
    if args.input.resolve() == output.resolve():
        parser.error("Refusing to overwrite the original survey")

    text = args.input.read_text(encoding="utf-8", errors="replace")
    result, counts = redact(text)
    output.write_text(result, encoding="utf-8")
    print(f"Redacted copy: {output}")
    for name, count in counts.items():
        print(f"  {name}: {count}")
    print("Review the copy manually before sharing; automatic redaction is not exhaustive.")


if __name__ == "__main__":
    main()
