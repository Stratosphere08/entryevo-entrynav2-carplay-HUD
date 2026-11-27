#!/usr/bin/env python3
"""Extract and sanitize outgoing IdentificationInformation packets from text logs.

The input may be a complete log or the narrow target-side survey output. Only
outgoing ThreadSendPacket messages with ID 0x1D01 are decoded. Raw packets and
unrelated identity, wireless, or location fields are never printed.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field
from pathlib import Path
import re
import sys
from typing import Iterable, Optional, Sequence, TextIO

from rgd_identification_preflight import (
    RgdDeclaration,
    RgdFormatError,
    _print_declarations,
    parse_identification_information,
)

IDENTIFICATION_MESSAGE_ID = 0x1D01
COMPLETE_MARKER = "Read-only RGD identification survey complete."
PACKET_PATTERN = re.compile(r"ThreadSendPacket.*?\[([^]]*)")


@dataclass(frozen=True)
class PrefixDetails:
    logged_body_bytes: int
    declared_body_bytes: int
    complete_outer_bytes: int
    complete_outer_group_ids: tuple[int, ...]
    trailing_group_id: Optional[int]
    partial_group30_recovered: bool


@dataclass
class Analysis:
    identification_count: int = 0
    truncated_identification_count: int = 0
    declarations: list[tuple[int, list[RgdDeclaration]]] = field(default_factory=list)
    prefix_details: dict[int, PrefixDetails] = field(default_factory=dict)
    malformed_packets: int = 0
    invalid_identification: int = 0
    completed: bool = False
    header_errors: int = 0
    length_mismatches: int = 0
    last_actual_bytes: Optional[int] = None
    last_declared_bytes: Optional[int] = None
    last_malformed_message_id: Optional[int] = None
    last_token_count: Optional[int] = None
    last_invalid_token_index: Optional[int] = None
    last_invalid_token_width: Optional[int] = None
    last_parsed_prefix_bytes: Optional[int] = None
    last_invalid_token_is_ellipsis: bool = False
    seen_identification_packets: set[tuple[bool, bytes]] = field(default_factory=set, repr=False)


def packet_byte_list_complete(line: str) -> bool:
    match = PACKET_PATTERN.search(line)
    return bool(match is not None and match.end(1) < len(line) and line[match.end(1)] == "]")


def packet_from_line(line: str) -> Optional[bytes]:
    """Return valid packet bytes, including a conservatively parsed log prefix."""
    if "ThreadSendPacket" not in line:
        return None
    match = PACKET_PATTERN.search(line)
    if match is None:
        return b""
    body = match.group(1)
    if not body.strip():
        return b""
    complete = packet_byte_list_complete(line)
    tokens = body.split(",")
    values = bytearray()
    for index, raw_token in enumerate(tokens):
        token = raw_token.strip()
        if re.fullmatch(r"[0-9A-Fa-f]{1,2}", token) is None:
            if not complete and index == len(tokens) - 1:
                break
            return b""
        if not complete and index == len(tokens) - 1 and len(token) == 1:
            break
        values.append(int(token, 16))
    return bytes(values)


def diagnose_packet_text(line: str) -> tuple[int, Optional[int], Optional[int], int, bool]:
    """Return token positions and widths only, never the offending text."""
    match = PACKET_PATTERN.search(line)
    if match is None:
        return 0, None, None, 0, False
    tokens = match.group(1).split(",")
    for index, token in enumerate(tokens):
        token = token.strip()
        if re.fullmatch(r"[0-9A-Fa-f]{1,2}", token) is None:
            return len(tokens), index, len(token), index, token == "..."
    return len(tokens), None, None, len(tokens), False


def complete_tlv_prefix(data: bytes, context: str) -> tuple[int, tuple[int, ...], Optional[int]]:
    """Return complete TLV boundaries and the next ID without reading its payload."""
    complete_length = 0
    parameter_ids = []
    while complete_length < len(data):
        remaining = len(data) - complete_length
        if remaining < 4:
            break
        total_length = int.from_bytes(data[complete_length : complete_length + 2], "big")
        parameter_id = int.from_bytes(data[complete_length + 2 : complete_length + 4], "big")
        if total_length < 4:
            raise RgdFormatError(f"{context}: TLV length below 4")
        if total_length > remaining:
            return complete_length, tuple(parameter_ids), parameter_id
        parameter_ids.append(parameter_id)
        complete_length += total_length
    return complete_length, tuple(parameter_ids), None


def parse_identification_information_prefix(
    data: bytes, declared_body_bytes: int
) -> tuple[list[RgdDeclaration], PrefixDetails]:
    """Parse complete groups and required fields of a partial trailing Group 30."""
    complete_length, group_ids, trailing_group_id = complete_tlv_prefix(
        data, "IdentificationInformation prefix"
    )
    declarations = parse_identification_information(data[:complete_length])
    partial_group30_recovered = False
    if trailing_group_id == 30:
        inner = data[complete_length + 4 :]
        inner_length, inner_ids, _ = complete_tlv_prefix(inner, "partial Group 30")
        if 0 in inner_ids and 1 in inner_ids:
            synthetic_group = (
                (inner_length + 4).to_bytes(2, "big")
                + (30).to_bytes(2, "big")
                + inner[:inner_length]
            )
            declarations.extend(parse_identification_information(synthetic_group))
            partial_group30_recovered = True
    details = PrefixDetails(
        logged_body_bytes=len(data),
        declared_body_bytes=declared_body_bytes,
        complete_outer_bytes=complete_length,
        complete_outer_group_ids=group_ids,
        trailing_group_id=trailing_group_id,
        partial_group30_recovered=partial_group30_recovered,
    )
    return declarations, details


def analyze_lines(lines: Iterable[str]) -> Analysis:
    result = Analysis()
    for line in lines:
        if line.strip() == COMPLETE_MARKER:
            result.completed = True
        packet = packet_from_line(line)
        if packet is None:
            continue
        complete_byte_list = packet_byte_list_complete(line)
        if len(packet) < 6 or packet[:2] != b"\x40\x40":
            result.malformed_packets += 1
            result.header_errors += 1
            (
                result.last_token_count,
                result.last_invalid_token_index,
                result.last_invalid_token_width,
                result.last_parsed_prefix_bytes,
                result.last_invalid_token_is_ellipsis,
            ) = diagnose_packet_text(line)
            continue
        declared_length = int.from_bytes(packet[2:4], "big")
        message_id = int.from_bytes(packet[4:6], "big")
        length_mismatch = complete_byte_list and declared_length != len(packet)
        impossible_prefix = not complete_byte_list and declared_length < len(packet)
        if length_mismatch or impossible_prefix:
            result.malformed_packets += 1
            result.length_mismatches += 1
            result.last_actual_bytes = len(packet)
            result.last_declared_bytes = declared_length
            result.last_malformed_message_id = message_id
            continue
        if message_id != IDENTIFICATION_MESSAGE_ID:
            continue
        packet_key = (complete_byte_list, packet)
        if packet_key in result.seen_identification_packets:
            continue
        result.seen_identification_packets.add(packet_key)

        result.identification_count += 1
        if not complete_byte_list:
            result.truncated_identification_count += 1
        index = result.identification_count
        try:
            if complete_byte_list:
                declarations = parse_identification_information(packet[6:])
            else:
                declarations, details = parse_identification_information_prefix(
                    packet[6:], declared_length - 6
                )
                result.prefix_details[index] = details
        except RgdFormatError:
            result.invalid_identification += 1
            continue
        result.declarations.append((index, declarations))
    return result


def print_analysis(result: Analysis, require_complete: bool) -> int:
    failed = (
        result.malformed_packets
        or result.invalid_identification
        or (require_complete and not result.completed)
    )
    print(
        "CAPTURE "
        f"status={'COMPLETE' if result.completed else 'NO_COMPLETION_MARKER'} "
        f"identificationMessages={result.identification_count} "
        f"truncatedIdentificationMessages={result.truncated_identification_count}"
    )
    if failed:
        print(
            "INPUT_ERROR "
            f"malformedPackets={result.malformed_packets} "
            f"headerErrors={result.header_errors} "
            f"lengthMismatches={result.length_mismatches} "
            f"invalidIdentificationMessages={result.invalid_identification} "
            f"missingCompletionMarker={int(require_complete and not result.completed)}"
        )
        if result.length_mismatches:
            print(
                "PACKET_LENGTH_MISMATCH "
                f"lastMessageID=0x{result.last_malformed_message_id:04x} "
                f"lastDeclaredLength={result.last_declared_bytes} "
                f"lastLoggedBytes={result.last_actual_bytes}"
            )
        if result.header_errors:
            print(
                "PACKET_TEXT_DIAGNOSTIC "
                f"tokenCount={result.last_token_count} "
                f"invalidTokenIndex={result.last_invalid_token_index} "
                f"invalidTokenWidth={result.last_invalid_token_width} "
                f"parsedPrefixBytes={result.last_parsed_prefix_bytes} "
                f"isEllipsis={int(result.last_invalid_token_is_ellipsis)}"
            )
        print("Raw packets and unrelated log fields were not printed.")
        return 2

    for index, declarations in result.declarations:
        print(f"IDENTIFICATION_MESSAGE index={index}")
        details = result.prefix_details.get(index)
        if details is not None:
            group_ids = ",".join(f"0x{value:04x}" for value in details.complete_outer_group_ids)
            trailing = (
                "none"
                if details.trailing_group_id is None
                else f"0x{details.trailing_group_id:04x}"
            )
            print(
                "TRUNCATED_PREFIX "
                f"loggedBodyBytes={details.logged_body_bytes} "
                f"declaredBodyBytes={details.declared_body_bytes} "
                f"completeOuterBytes={details.complete_outer_bytes} "
                f"completeOuterGroupIDs=[{group_ids}] "
                f"trailingGroupID={trailing} "
                f"partialGroup30Recovered={int(details.partial_group30_recovered)}"
            )
        _print_declarations(declarations)

    declaration_count = sum(len(items) for _, items in result.declarations)
    partial_group30_header = any(
        details.trailing_group_id == 30 for details in result.prefix_details.values()
    )
    if result.identification_count == 0:
        print("RGD_GROUP30 status=UNVERIFIED reason=NO_IDENTIFICATION_INFORMATION_CAPTURED")
        print("No Group 30 support conclusion can be drawn without an IdentificationInformation message.")
        return 4
    if declaration_count == 0 and partial_group30_header:
        print("RGD_GROUP30 status=HEADER_OBSERVED_DETAILS_INCOMPLETE")
        print("The Group 30 header is present, but its required fields were not fully logged.")
        return 4
    if declaration_count == 0 and result.truncated_identification_count:
        print("RGD_GROUP30 status=UNVERIFIED reason=TRUNCATED_IDENTIFICATION_INFORMATION")
        print("No complete outer Group 30 tuple was present in the logged prefix.")
        return 4
    if declaration_count == 0:
        print(
            "RGD_GROUP30 status=NOT_DECLARED_IN_CAPTURED_IDENTIFICATION "
            f"identificationMessages={result.identification_count}"
        )
        print("This result applies only to the captured connection and firmware state.")
        return 3

    print(f"RGD_GROUP30 status=DECLARED count={declaration_count}")
    if any(details.partial_group30_recovered for details in result.prefix_details.values()):
        print("A partial Group 30 was recovered only after both required fields were complete.")
        print("Capabilities beyond the log truncation point remain unknown, not undeclared.")
    print("Incomplete trailing TLV primitives were ignored; raw payloads were not printed.")
    print("No Start request or runtime modification was performed.")
    return 0


def build_argument_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Parse outgoing iAP2 IdentificationInformation log packets without dumping them."
    )
    parser.add_argument("--file", type=Path, help="text log or narrow survey output; default is stdin")
    parser.add_argument(
        "--require-complete",
        action="store_true",
        help="require the target survey completion marker",
    )
    return parser


def main(argv: Optional[Sequence[str]] = None, stdin: Optional[TextIO] = None) -> int:
    args = build_argument_parser().parse_args(argv)
    try:
        if args.file is not None:
            with args.file.open("r", encoding="utf-8", errors="replace") as source:
                result = analyze_lines(source)
        else:
            result = analyze_lines(stdin if stdin is not None else sys.stdin)
    except OSError:
        print("INPUT_ERROR source could not be read", file=sys.stderr)
        return 2
    return print_analysis(result, args.require_complete)


if __name__ == "__main__":
    raise SystemExit(main())
