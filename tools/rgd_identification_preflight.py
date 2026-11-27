#!/usr/bin/env python3
"""Offline, read-only Group 30 IdentificationInformation preflight checker.

Input is the complete IdentificationInformation message-body parameter stream,
not an iAP2 link frame. The tool never connects to a vehicle or an iPhone.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path
import re
import sys
from typing import Iterable, Optional, Sequence

GROUP_ROUTE_GUIDANCE = 30
COMPONENT_NAME = "RouteGuidanceDisplayComponent"
CAPABILITY_NAMES = {
    2: "maxCurrentRoadNameLength",
    3: "maxDestinationNameLength",
    4: "maxAfterManeuverRoadNameLength",
    5: "maxManeuverDescriptionLength",
    6: "maxGuidanceManeuverCapacity",
}


class RgdFormatError(ValueError):
    """The supplied bytes are not a safe, unambiguous declaration stream."""


@dataclass(frozen=True)
class RgdDeclaration:
    component_id: int
    component_name: str
    capabilities: dict[str, int]
    unknown_parameter_ids: tuple[int, ...]


def _tlvs(data: bytes, context: str) -> Iterable[tuple[int, bytes]]:
    """Decode uint16 total_length / uint16 parameter_id / payload tuples."""
    offset = 0
    while offset < len(data):
        remaining = len(data) - offset
        if remaining < 4:
            raise RgdFormatError(f"{context}: truncated TLV header at byte {offset}")
        total_length = int.from_bytes(data[offset : offset + 2], "big")
        parameter_id = int.from_bytes(data[offset + 2 : offset + 4], "big")
        if total_length < 4:
            raise RgdFormatError(f"{context}: TLV total length is below 4 at byte {offset}")
        if total_length > remaining:
            raise RgdFormatError(f"{context}: truncated TLV payload at byte {offset}")
        payload = data[offset + 4 : offset + total_length]
        yield parameter_id, payload
        offset += total_length


def _single_value(parameters: dict[int, bytes], parameter_id: int, context: str) -> bytes:
    if parameter_id not in parameters:
        raise RgdFormatError(f"{context}: missing required parameter {parameter_id}")
    return parameters[parameter_id]


def _collect_parameters(data: bytes, context: str) -> tuple[dict[int, bytes], list[int]]:
    known: dict[int, bytes] = {}
    unknown: list[int] = []
    for parameter_id, payload in _tlvs(data, context):
        if parameter_id == 0 or parameter_id == 1 or parameter_id in CAPABILITY_NAMES:
            if parameter_id in known:
                raise RgdFormatError(f"{context}: duplicate parameter {parameter_id}")
            known[parameter_id] = payload
        else:
            unknown.append(parameter_id)
    return known, unknown


def parse_identification_information(data: bytes) -> list[RgdDeclaration]:
    """Parse all valid Group 30 declarations from an outer parameter stream."""
    declarations: list[RgdDeclaration] = []
    for group_index, (group_id, group_payload) in enumerate(
        _tlvs(data, "IdentificationInformation")
    ):
        if group_id != GROUP_ROUTE_GUIDANCE:
            continue
        context = f"Group 30 declaration at outer index {group_index}"
        parameters, unknown = _collect_parameters(group_payload, context)

        component_payload = _single_value(parameters, 0, context)
        if len(component_payload) != 2:
            raise RgdFormatError(f"{context}: component ID length is not 2")
        component_id = int.from_bytes(component_payload, "big")
        if component_id == 0:
            raise RgdFormatError(f"{context}: component ID zero")

        name_payload = _single_value(parameters, 1, context)
        if len(name_payload) < 2 or not name_payload.endswith(b"\x00"):
            raise RgdFormatError(f"{context}: component name is not NUL-terminated")
        name_bytes = name_payload[:-1]
        if b"\x00" in name_bytes:
            raise RgdFormatError(f"{context}: embedded NUL in component name")
        try:
            component_name = name_bytes.decode("ascii")
        except UnicodeDecodeError as error:
            raise RgdFormatError(f"{context}: component name is not ASCII") from error
        if component_name != COMPONENT_NAME:
            raise RgdFormatError(
                f"{context}: unexpected component name {component_name!r}"
            )

        capabilities: dict[str, int] = {}
        for parameter_id, capability_name in CAPABILITY_NAMES.items():
            if parameter_id not in parameters:
                continue
            payload = parameters[parameter_id]
            if len(payload) != 2:
                raise RgdFormatError(
                    f"{context}: {capability_name} length is not 2"
                )
            capabilities[capability_name] = int.from_bytes(payload, "big")

        declarations.append(
            RgdDeclaration(
                component_id=component_id,
                component_name=component_name,
                capabilities=capabilities,
                unknown_parameter_ids=tuple(unknown),
            )
        )

    seen: set[int] = set()
    for declaration in declarations:
        if declaration.component_id in seen:
            raise RgdFormatError(
                f"duplicate Group 30 component ID 0x{declaration.component_id:04x}"
            )
        seen.add(declaration.component_id)
    return declarations


def parse_component_id(text: str) -> int:
    try:
        value = int(text, 0)
    except ValueError as error:
        raise argparse.ArgumentTypeError(f"invalid component ID: {text}") from error
    if not 1 <= value <= 0xFFFF:
        raise argparse.ArgumentTypeError("component ID must be in range 1..65535")
    return value


def _print_declarations(declarations: Sequence[RgdDeclaration]) -> None:
    print(f"RGD_DECLARATIONS count={len(declarations)}")
    for declaration in declarations:
        print(
            f"  componentID=0x{declaration.component_id:04x} "
            f"name={declaration.component_name}"
        )
        for capability_name in CAPABILITY_NAMES.values():
            if capability_name in declaration.capabilities:
                print(f"    {capability_name}={declaration.capabilities[capability_name]}")
        if declaration.unknown_parameter_ids:
            unknown = ",".join(str(value) for value in declaration.unknown_parameter_ids)
            print(f"    unknownParameterIDs={unknown}")


def build_argument_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Parse Group 30 declarations from an IdentificationInformation "
            "message-body parameter stream; no vehicle connection is made."
        )
    )
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--hex", dest="hex_text", help="complete outer TLV stream as hex")
    source.add_argument("--file", type=Path, help="binary file containing the outer TLV stream")
    parser.add_argument("--candidate-id", type=parse_component_id)
    parser.add_argument(
        "--occupied-id",
        type=parse_component_id,
        action="append",
        default=[],
        help=(
            "additional known occupied ID; repeat as needed. Automatic conflict "
            "checking otherwise covers Group 30 only"
        ),
    )
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = build_argument_parser().parse_args(argv)
    try:
        if args.hex_text is not None:
            compact_hex = re.sub(r"[\s:]", "", args.hex_text)
            if not compact_hex or len(compact_hex) % 2 != 0:
                raise RgdFormatError("hex input is empty or has an odd number of digits")
            try:
                data = bytes.fromhex(compact_hex)
            except ValueError as error:
                raise RgdFormatError("hex input contains non-hexadecimal characters") from error
        else:
            data = args.file.read_bytes()
        declarations = parse_identification_information(data)
    except (OSError, RgdFormatError) as error:
        print(f"INPUT_ERROR: {error}", file=sys.stderr)
        return 2

    if not declarations:
        print(
            "NO_RGD_DECLARATION: the supplied stream contains no Group 30; "
            "this alone does not prove that runtime RGD is unsupported"
        )
        return 3

    _print_declarations(declarations)
    declared_ids = {declaration.component_id for declaration in declarations}
    if args.candidate_id is not None:
        if args.candidate_id in declared_ids or args.candidate_id in args.occupied_id:
            print(f"CANDIDATE_CONFLICT: 0x{args.candidate_id:04x} is already occupied")
            return 1
        print(
            f"CANDIDATE_AVAILABLE: 0x{args.candidate_id:04x}; "
            "scope=Group30+explicit-occupied-IDs"
        )
    else:
        print("GROUP30_PARSE_OK: no candidate ID was supplied")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
