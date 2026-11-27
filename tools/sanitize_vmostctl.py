#!/usr/bin/env python3
"""Summarize vmostctl messages without copying sensitive payloads or raw lines."""

import argparse
import re
from collections import Counter
from pathlib import Path

# vmostMessageToString emits, for example:
# CTRL(0):1a0.82.00.c04.9.0601780072
# 0x4 ???(4):1a0.82.00.c04.9.0601780072
MESSAGE_RE = re.compile(
    r"(?P<label>CTRL|HIGH|PACK|0x[0-9A-Fa-f]+\s+\?\?\?)"
    r"\((?P<channel>[0-9]+)\):"
    r"(?P<address>[0-9A-Fa-f]{3})\."
    r"(?P<fblock>[0-9A-Fa-f]{2})\."
    r"(?P<instance>[0-9A-Fa-f]{2})\."
    r"(?P<function>[0-9A-Fa-f]{3})\."
    r"(?P<optype>[0-9A-Fa-f])\."
    r"(?P<payload>(?:[0-9A-Fa-f]{2})*)"
    r"(?![0-9A-Fa-f])"
)
REGISTER_RE = re.compile(r"Register Shadow FBlock \(([0-9A-Fa-f]{2})\.([0-9A-Fa-f]{2})\)\.\.\.")
DEREGISTER_RE = re.compile(r"Deregister Shadow FBlock \(([0-9A-Fa-f]{2})\.([0-9A-Fa-f]{2})\)\.\.\.")
WAIT_RE = re.compile(r"Waiting to receive ([0-9]+) messages but MAX ([0-9]+) seconds")
RECEIVED_RE = re.compile(r"Received total of ([0-9]+) messages")
VMOST_ERROR_RE = re.compile(
    r"Error occurred executing (?:the )?VMOST function called from file .* "
    r"- line: ([0-9]+) - Error code: (?:(-?\d+)|([A-Z0-9_]+))"
)
SIGNAL_RE = re.compile(r"Received signal ([0-9]+)\. Initiating shutdown procedure")
C04_FUNCTION = 0xC04
C04_PAYLOAD_LIMIT = 7


def _status_for_line(line):
    match = REGISTER_RE.search(line)
    if match:
        return f"status.register_shadow=0x{match.group(1).upper()}.{match.group(2).upper()}"
    match = DEREGISTER_RE.search(line)
    if match:
        return f"status.deregister_shadow=0x{match.group(1).upper()}.{match.group(2).upper()}"
    match = WAIT_RE.search(line)
    if match:
        return f"status.wait_messages={match.group(1)} status.wait_seconds={match.group(2)}"
    match = RECEIVED_RE.search(line)
    if match:
        return f"status.received_total={match.group(1)}"
    match = VMOST_ERROR_RE.search(line)
    if match:
        code = match.group(2) if match.group(2) is not None else match.group(3)
        return f"status.vmost_error={code} status.vmost_error_line={match.group(1)}"
    match = SIGNAL_RE.search(line)
    if match:
        return f"status.received_signal={match.group(1)}"
    if "Disconnecting from vmostd..." in line:
        return "status.disconnecting=yes"
    if ": Connecting to vmost...." in line:
        return "status.connecting=yes"
    if "MOST network is OFF" in line:
        return "status.most_network=off"
    if "MOST network is READY" in line:
        return "status.most_network=ready"
    if "Could not register for events!" in line:
        return "status.event_registration=failed"
    if "Error retrieving FBlock Shadows!" in line:
        return "status.shadow_query=failed"
    if "Error retrieving FBlocks!" in line:
        return "status.fblock_query=failed"
    if "Error parsing parameters!" in line:
        return "status.parameter_parsing=failed"
    if "error while loading shared libraries:" in line:
        match = re.search(
            r"error while loading shared libraries: ([A-Za-z0-9_.+-]+):", line
        )
        library = match.group(1) if match else "unidentified"
        return f"status.shared_library_loading=failed status.shared_library={library}"
    if "Permission denied" in line:
        return "status.permission=denied"
    if "No such file or directory" in line:
        return "status.file_or_command=missing"
    if "Connection refused" in line:
        return "status.connection=refused"
    if "Connection timed out" in line:
        return "status.connection=timeout"
    if line.strip() == "Error!":
        return "status.connection=failed"
    return None


def sanitize(text):
    messages = Counter()
    statuses = Counter()
    unrecognized_lines = 0
    truncated_c04 = 0

    for line in text.splitlines():
        match = MESSAGE_RE.search(line)
        if match:
            payload = match.group("payload").upper()
            function = int(match.group("function"), 16)
            payload_length = len(payload) // 2
            if function == C04_FUNCTION:
                if payload_length > C04_PAYLOAD_LIMIT:
                    truncated_c04 += 1
                payload_summary = payload[: C04_PAYLOAD_LIMIT * 2] or "-"
                payload_suffix = "truncated" if payload_length > C04_PAYLOAD_LIMIT else "retained"
            else:
                payload_summary = "dropped"
                payload_suffix = "dropped"
            key = (
                int(match.group("channel")),
                int(match.group("address"), 16),
                int(match.group("fblock"), 16),
                int(match.group("instance"), 16),
                function,
                int(match.group("optype"), 16),
                payload_length,
                payload_summary,
                payload_suffix,
            )
            messages[key] += 1
            continue

        status = _status_for_line(line)
        if status:
            statuses[status] += 1
        elif line.strip():
            unrecognized_lines += 1

    lines = [
        "format=fail-closed-vmostctl-summary-v1",
        f"messages.recognized={sum(messages.values())}",
        f"messages.unique={len(messages)}",
        f"lines.unrecognized_dropped={unrecognized_lines}",
        f"c04.payloads_truncated={truncated_c04}",
    ]
    lines.extend(f"{status} count={count}" for status, count in sorted(statuses.items()))
    for key, count in sorted(messages.items()):
        channel, address, fblock, instance, function, optype, length, payload, suffix = key
        lines.append(
            f"message count={count} channel={channel} address=0x{address:03X} "
            f"fblock=0x{fblock:02X} instance=0x{instance:02X} "
            f"function=0x{function:03X} optype=0x{optype:X} "
            f"payload_len={length} payload={payload} payload_handling={suffix}"
        )
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path, nargs="?")
    args = parser.parse_args()
    output = args.output
    if output is None:
        output = args.input.with_name(args.input.stem + ".sanitized.txt")
    if args.input.resolve() == output.resolve():
        parser.error("Refusing to overwrite the original capture")

    text = args.input.read_text(encoding="utf-8", errors="replace")
    result = sanitize(text)
    output.write_text(result, encoding="utf-8")
    print(f"Sanitized summary: {output}")
    print("Only recognized metadata and short C04 fields were copied; raw lines were dropped.")


if __name__ == "__main__":
    main()
