#!/usr/bin/env python3
"""Sanitize native NmeDumpMetapool RGD entries from existing CarPlay logs.

Only six known IAP_RGD metanames are interpreted. Raw log lines, arbitrary
strings, identities, wireless data and locations are never printed. A dump is
kept separate per input file and per ItemCount marker so fields from different
sessions cannot be combined into a synthetic declaration.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field
from pathlib import Path
import re
import sys
from typing import Iterable, Optional, Sequence, TextIO

COMPLETE_MARKER = "Read-only RGD metapool log survey complete."
FILE_BEGIN_PATTERN = re.compile(r"^METAPOOL_LOG_FILE_BEGIN ordinal=[0-9]+$")
FILE_END_PATTERN = re.compile(r"^METAPOOL_LOG_FILE_END ordinal=[0-9]+$")
ITEM_COUNT_PATTERN = re.compile(r"ItemCount: (?P<value>[0-9]+)")
MEMORY_USAGE_PATTERN = re.compile(r"MemoryUsage: (?P<value>[0-9]+) bytes")
ENTRY_PATTERN = re.compile(
    r"title (?P<title>[0-9]+) index (?P<index>[0-9]+) "
    r"(?P<metaname>IAP_RGD_[A-Z0-9_]+):[ \t]*"
)
COMPONENT_VALUE_PATTERN = re.compile(
    r'^"RouteGuidanceDisplayComponent"(?:, lang: .{4})?$'
)
FIELD_NAMES = {
    "IAP_RGD_COMPONENT_NAME": "componentName",
    "IAP_RGD_MAXCURROADNAMELEN": "maxCurrentRoadNameLength",
    "IAP_RGD_MAXDESTNAMELEN": "maxDestinationNameLength",
    "IAP_RGD_MAXMANROADNAMELEN": "maxAfterManeuverRoadNameLength",
    "IAP_RGD_MAXMANDESCLEN": "maxManeuverDescriptionLength",
    "IAP_RGD_MAXMANEUVERCAPACITY": "maxGuidanceManeuverCapacity",
}
UINT16_MAX = 0xFFFF
UINT32_MAX = 0xFFFFFFFF


@dataclass(frozen=True)
class Observation:
    state: str
    value: Optional[int] = None


@dataclass
class Component:
    title: int
    index: int
    observations: dict[str, list[Observation]] = field(default_factory=dict)


@dataclass
class Dump:
    ordinal: int
    file_ordinal: int
    item_count_seen: bool = False
    memory_usage_seen: bool = False
    header_valid: bool = True
    components: dict[tuple[int, int], Component] = field(default_factory=dict)
    malformed_entries: int = 0
    unknown_rgd_entries: int = 0

    @property
    def complete_header(self) -> bool:
        return self.header_valid and self.item_count_seen and self.memory_usage_seen


@dataclass(frozen=True)
class Declaration:
    dump_ordinal: int
    component: Component
    capabilities: dict[str, int]


@dataclass
class Analysis:
    completed: bool = False
    file_count: int = 0
    match_limit_reached: int = 0
    dumps: list[Dump] = field(default_factory=list)
    orphan_headers: int = 0
    orphan_rgd_entries: int = 0
    declarations: list[Declaration] = field(default_factory=list)
    incomplete_components: list[tuple[int, Component]] = field(default_factory=list)
    duplicate_fields: int = 0
    conflicting_fields: int = 0
    hidden_fields: int = 0
    malformed_fields: int = 0
    wrong_component_names: int = 0

    @property
    def malformed_entries(self) -> int:
        return sum(item.malformed_entries for item in self.dumps)

    @property
    def unknown_rgd_entries(self) -> int:
        return sum(item.unknown_rgd_entries for item in self.dumps)


def _bounded_decimal(text: str, maximum: int) -> Optional[int]:
    if not text or not text.isascii() or not text.isdigit() or len(text) > 10:
        return None
    value = int(text, 10)
    return value if 0 <= value <= maximum else None


def _classify_value(metaname: str, raw_value: str) -> Observation:
    value = raw_value.strip()
    if value == "[undisclosed]":
        return Observation("HIDDEN")
    if metaname == "IAP_RGD_COMPONENT_NAME":
        if COMPONENT_VALUE_PATTERN.fullmatch(value):
            return Observation("VALID", 1)
        return Observation("WRONG_COMPONENT_NAME")
    if not value.isascii() or not value.isdigit() or len(value) > 5:
        return Observation("MALFORMED")
    number = int(value, 10)
    if number > UINT16_MAX:
        return Observation("MALFORMED")
    return Observation("VALID", number)


def analyze_lines(lines: Iterable[str]) -> Analysis:
    result = Analysis()
    current_dump: Optional[Dump] = None
    implicit_file_started = False

    for source_line in lines:
        line = source_line.strip()
        if line == COMPLETE_MARKER:
            result.completed = True
            continue
        if FILE_BEGIN_PATTERN.fullmatch(line):
            result.file_count += 1
            current_dump = None
            continue
        if FILE_END_PATTERN.fullmatch(line):
            current_dump = None
            continue
        if line == "METAPOOL_MATCH_LIMIT_REACHED":
            result.match_limit_reached += 1
            continue
        if not implicit_file_started:
            # Also accept a raw log or a synthetic test stream without file markers.
            result.file_count = max(result.file_count, 1)
            implicit_file_started = True

        item_match = ITEM_COUNT_PATTERN.search(line)
        if item_match is not None:
            dump = Dump(len(result.dumps) + 1, result.file_count)
            dump.item_count_seen = True
            if _bounded_decimal(item_match.group("value"), UINT32_MAX) is None:
                dump.header_valid = False
            result.dumps.append(dump)
            current_dump = dump
            continue

        memory_match = MEMORY_USAGE_PATTERN.search(line)
        if memory_match is not None:
            if current_dump is None:
                result.orphan_headers += 1
            else:
                if current_dump.memory_usage_seen:
                    current_dump.header_valid = False
                current_dump.memory_usage_seen = True
                if _bounded_decimal(memory_match.group("value"), UINT32_MAX) is None:
                    current_dump.header_valid = False
            continue

        entry_match = ENTRY_PATTERN.search(line)
        if entry_match is None:
            continue
        if current_dump is None:
            result.orphan_rgd_entries += 1
            continue

        metaname = entry_match.group("metaname")
        if metaname not in FIELD_NAMES:
            current_dump.unknown_rgd_entries += 1
            continue
        title = _bounded_decimal(entry_match.group("title"), UINT16_MAX)
        index = _bounded_decimal(entry_match.group("index"), UINT16_MAX)
        if title is None or index is None:
            current_dump.malformed_entries += 1
            continue
        key = (title, index)
        component = current_dump.components.setdefault(key, Component(title, index))
        observation = _classify_value(metaname, line[entry_match.end() :])
        component.observations.setdefault(metaname, []).append(observation)

    for dump in result.dumps:
        for component in dump.components.values():
            capabilities: dict[str, int] = {}
            component_valid = dump.complete_header and component.title == 0 and component.index > 0
            for metaname, output_name in FIELD_NAMES.items():
                observations = component.observations.get(metaname, [])
                if len(observations) > 1:
                    result.duplicate_fields += len(observations) - 1
                if not observations:
                    component_valid = False
                    continue
                states = {item.state for item in observations}
                if "HIDDEN" in states:
                    result.hidden_fields += 1
                    component_valid = False
                if "MALFORMED" in states:
                    result.malformed_fields += 1
                    component_valid = False
                if "WRONG_COMPONENT_NAME" in states:
                    result.wrong_component_names += 1
                    component_valid = False
                valid_values = {item.value for item in observations if item.state == "VALID"}
                if len(valid_values) != 1 or len(valid_values) + len(states - {"VALID"}) != 1:
                    # This also rejects valid/hidden and valid/malformed mixtures.
                    if len(valid_values) > 1:
                        result.conflicting_fields += 1
                    component_valid = False
                if len(valid_values) == 1 and states == {"VALID"}:
                    if metaname != "IAP_RGD_COMPONENT_NAME":
                        capabilities[output_name] = next(iter(valid_values))  # type: ignore[arg-type]
            if component_valid:
                result.declarations.append(Declaration(dump.ordinal, component, capabilities))
            else:
                result.incomplete_components.append((dump.ordinal, component))
    return result


def _component_diagnostics(component: Component) -> str:
    missing = []
    hidden = []
    malformed = []
    wrong_name = []
    duplicates = []
    conflicts = []
    for metaname, output_name in FIELD_NAMES.items():
        observations = component.observations.get(metaname, [])
        if not observations:
            missing.append(output_name)
            continue
        states = {item.state for item in observations}
        if "HIDDEN" in states:
            hidden.append(output_name)
        if "MALFORMED" in states:
            malformed.append(output_name)
        if "WRONG_COMPONENT_NAME" in states:
            wrong_name.append(output_name)
        if len(observations) > 1:
            duplicates.append(output_name)
        values = {item.value for item in observations if item.state == "VALID"}
        if len(values) > 1:
            conflicts.append(output_name)
    return (
        f"missing=[{','.join(missing)}] hidden=[{','.join(hidden)}] "
        f"malformed=[{','.join(malformed)}] wrongName=[{','.join(wrong_name)}] "
        f"duplicates=[{','.join(duplicates)}] conflicts=[{','.join(conflicts)}]"
    )


def print_analysis(result: Analysis, require_complete: bool) -> int:
    complete_headers = sum(item.complete_header for item in result.dumps)
    print(
        "CAPTURE "
        f"status={'COMPLETE' if result.completed else 'NO_COMPLETION_MARKER'} "
        f"files={result.file_count} metapoolDumps={len(result.dumps)} "
        f"completeDumpHeaders={complete_headers} "
        f"matchLimitReached={result.match_limit_reached}"
    )
    print(
        "SANITIZED_COUNTS "
        f"orphanHeaders={result.orphan_headers} orphanRgdEntries={result.orphan_rgd_entries} "
        f"unknownRgdEntries={result.unknown_rgd_entries} malformedEntries={result.malformed_entries} "
        f"duplicateFields={result.duplicate_fields} conflictingFields={result.conflicting_fields} "
        f"hiddenFields={result.hidden_fields} malformedFields={result.malformed_fields} "
        f"wrongComponentNames={result.wrong_component_names}"
    )
    if require_complete and not result.completed:
        print("INPUT_ERROR missingCompletionMarker=1")
        print("Raw log lines and arbitrary metadata values were not printed.")
        return 2

    for declaration in result.declarations:
        component = declaration.component
        print(
            "RGD_COMPONENT status=COMPLETE "
            f"dump={declaration.dump_ordinal} title={component.title} index={component.index} "
            f"componentID=0x{component.index:04x} componentNameMatches=1"
        )
        for metaname, output_name in FIELD_NAMES.items():
            if metaname == "IAP_RGD_COMPONENT_NAME":
                continue
            print(f"RGD_CAPABILITY componentID=0x{component.index:04x} {output_name}={declaration.capabilities[output_name]}")
    for dump_ordinal, component in result.incomplete_components:
        eligibility = "NATIVE_CANDIDATE" if component.title == 0 and component.index > 0 else "NOT_NATIVE_CANDIDATE"
        print(
            "RGD_COMPONENT status=INCOMPLETE "
            f"dump={dump_ordinal} title={component.title} index={component.index} "
            f"eligibility={eligibility} {_component_diagnostics(component)}"
        )

    print(
        "EVIDENCE_BOUNDARY nativeEnumeratorRequires title=0; componentID=index; "
        "allSixFieldsRequiredByThisScanner=1"
    )
    if result.declarations:
        print(f"RGD_METAPOOL status=DECLARED count={len(result.declarations)}")
        print("RGD declaration fields were observed in an existing native IAP-open metapool dump.")
        print("This applies to the dumped session; it does not prove current iPhone acceptance or guidance delivery.")
        print("Raw log lines and arbitrary metadata values were not printed.")
        return 0

    if result.dumps:
        reason = "INCOMPLETE_OR_INVALID_METAPOOL_DUMP"
    elif result.orphan_rgd_entries:
        reason = "RGD_ENTRIES_WITHOUT_DUMP_HEADER"
    else:
        reason = "NO_METAPOOL_DUMP_FOUND"
    print(f"RGD_METAPOOL status=UNVERIFIED reason={reason}")
    print("No dump or an incomplete dump is not evidence that RGD is unsupported or undeclared.")
    print("No new engine, runtime query, reconnect, verbosity change, or target modification was performed.")
    print("Raw log lines and arbitrary metadata values were not printed.")
    return 4


def build_argument_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Parse and sanitize existing NmeDumpMetapool RGD log entries."
    )
    parser.add_argument("--file", type=Path, help="narrow survey output or text log; default is stdin")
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
