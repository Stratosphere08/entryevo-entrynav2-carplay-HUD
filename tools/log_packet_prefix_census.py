#!/usr/bin/env python3
"""Print only outgoing packet-header counts; never print packet payloads."""

from collections import Counter
from pathlib import Path
import re
import sys

PATTERN = re.compile(r"ThreadSendPacket.*?\[([^]]*)\]")


def main(path: Path) -> int:
    counts = Counter()
    malformed = 0
    with path.open("r", encoding="utf-8", errors="replace") as source:
        for line in source:
            match = PATTERN.search(line)
            if match is None:
                continue
            tokens = [token.strip() for token in match.group(1).split(",")]
            if len(tokens) < 6 or any(
                re.fullmatch(r"[0-9A-Fa-f]{1,2}", token) is None for token in tokens[:6]
            ):
                malformed += 1
                continue
            values = [int(token, 16) for token in tokens[:6]]
            shapes = ",".join("X" * len(token) for token in tokens[:6])
            message_id = (values[4] << 8) | values[5]
            declared_length = (values[2] << 8) | values[3]
            counts[(shapes, values[0], values[1], message_id, declared_length)] += 1
    for (shapes, magic0, magic1, message_id, declared_length), count in sorted(counts.items()):
        print(
            f"count={count} tokenShapes={shapes} magic={magic0:02X}{magic1:02X} "
            f"messageID=0x{message_id:04X} declaredLength={declared_length}"
        )
    print(f"malformedHeaders={malformed}")
    print("Payload bytes and source lines were not printed.")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(f"Usage: {sys.argv[0]} LOG_FILE")
    raise SystemExit(main(Path(sys.argv[1])))
