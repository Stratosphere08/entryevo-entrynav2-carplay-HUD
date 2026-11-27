import contextlib
import importlib.util
import io
from pathlib import Path
import sys
import unittest

TOOLS = Path(__file__).parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
MODULE_PATH = TOOLS / "rgd_log_metapool.py"
SPEC = importlib.util.spec_from_file_location("rgd_log_metapool", MODULE_PATH)
MODULE = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = MODULE
SPEC.loader.exec_module(MODULE)

VALUES = {
    "IAP_RGD_MAXCURROADNAMELEN": 64,
    "IAP_RGD_MAXDESTNAMELEN": 128,
    "IAP_RGD_MAXMANROADNAMELEN": 256,
    "IAP_RGD_MAXMANDESCLEN": 320,
    "IAP_RGD_MAXMANEUVERCAPACITY": 8,
}


def entry(metaname, value, title=0, index=1):
    if metaname == "IAP_RGD_COMPONENT_NAME" and value not in ("[undisclosed]", "MALFORMED"):
        value = f'"{value}"'
    return f"prefix title {title:02d} index {index:02d} {metaname}: {value}\n"


def component_lines(title=0, index=1, name="RouteGuidanceDisplayComponent", changes=None):
    changes = changes or {}
    lines = [entry("IAP_RGD_COMPONENT_NAME", name, title, index)]
    for metaname, default in VALUES.items():
        lines.append(entry(metaname, changes.get(metaname, default), title, index))
    if "IAP_RGD_COMPONENT_NAME" in changes:
        lines[0] = entry(
            "IAP_RGD_COMPONENT_NAME", changes["IAP_RGD_COMPONENT_NAME"], title, index
        )
    return "".join(lines)


def capture(body="", complete=True, memory=True):
    text = "METAPOOL_LOG_FILE_BEGIN ordinal=1\n"
    text += "prefix ItemCount: 100\n"
    if memory:
        text += "prefix MemoryUsage: 4096 bytes\n"
    text += body
    text += "METAPOOL_LOG_FILE_END ordinal=1\n"
    if complete:
        text += MODULE.COMPLETE_MARKER + "\n"
    return text


def run_main(text, require_complete=True):
    argv = ["--require-complete"] if require_complete else []
    output = io.StringIO()
    with contextlib.redirect_stdout(output):
        status = MODULE.main(argv, stdin=io.StringIO(text))
    return status, output.getvalue()


class RgdLogMetapoolTests(unittest.TestCase):
    def test_complete_dump_and_all_six_fields(self):
        status, output = run_main(capture(component_lines()))
        self.assertEqual(status, 0)
        self.assertIn("RGD_METAPOOL status=DECLARED count=1", output)
        self.assertIn("title=0 index=1 componentID=0x0001", output)
        self.assertIn("maxCurrentRoadNameLength=64", output)
        self.assertIn("maxDestinationNameLength=128", output)
        self.assertIn("maxAfterManeuverRoadNameLength=256", output)
        self.assertIn("maxManeuverDescriptionLength=320", output)
        self.assertIn("maxGuidanceManeuverCapacity=8", output)

    def test_rgd_entries_without_dump_header_remain_unverified(self):
        text = component_lines() + MODULE.COMPLETE_MARKER + "\n"
        status, output = run_main(text)
        self.assertEqual(status, 4)
        self.assertIn("reason=RGD_ENTRIES_WITHOUT_DUMP_HEADER", output)
        self.assertNotIn("status=DECLARED", output)

    def test_missing_field_cannot_be_completed_from_another_dump(self):
        first = component_lines(changes={"IAP_RGD_MAXMANDESCLEN": "MALFORMED"})
        second = "prefix ItemCount: 100\nprefix MemoryUsage: 4096 bytes\n"
        second += entry("IAP_RGD_MAXMANDESCLEN", 320)
        status, output = run_main(capture(first + second))
        self.assertEqual(status, 4)
        self.assertIn("reason=INCOMPLETE_OR_INVALID_METAPOOL_DUMP", output)
        self.assertNotIn("status=DECLARED", output)

    def test_hidden_field_is_incomplete(self):
        body = component_lines(changes={"IAP_RGD_MAXCURROADNAMELEN": "[undisclosed]"})
        status, output = run_main(capture(body))
        self.assertEqual(status, 4)
        self.assertIn("hidden=[maxCurrentRoadNameLength]", output)
        self.assertNotIn("status=DECLARED", output)

    def test_wrong_component_name_is_not_echoed(self):
        body = component_lines(name="WrongPrivateComponentName")
        status, output = run_main(capture(body))
        self.assertEqual(status, 4)
        self.assertIn("wrongComponentNames=1", output)
        self.assertNotIn("WrongPrivateComponentName", output)
        self.assertNotIn("status=DECLARED", output)

    def test_malformed_negative_and_overflow_values_are_rejected(self):
        for value in ("12x", "-1", "65536", "+1", "999999999999999999999"):
            with self.subTest(value=value):
                body = component_lines(changes={"IAP_RGD_MAXMANEUVERCAPACITY": value})
                status, output = run_main(capture(body))
                self.assertEqual(status, 4)
                self.assertIn("malformed=[maxGuidanceManeuverCapacity]", output)
                self.assertNotIn(value, output)
                self.assertNotIn("status=DECLARED", output)

    def test_identical_duplicate_is_reported_but_conflict_is_rejected(self):
        duplicate = component_lines() + entry("IAP_RGD_MAXMANEUVERCAPACITY", 8)
        status, output = run_main(capture(duplicate))
        self.assertEqual(status, 0)
        self.assertIn("duplicateFields=1", output)
        conflict = component_lines() + entry("IAP_RGD_MAXMANEUVERCAPACITY", 9)
        status, output = run_main(capture(conflict))
        self.assertEqual(status, 4)
        self.assertIn("conflicts=[maxGuidanceManeuverCapacity]", output)
        self.assertNotIn("status=DECLARED", output)

    def test_missing_dump_and_survey_completion_markers(self):
        status, output = run_main(capture(component_lines(), memory=False))
        self.assertEqual(status, 4)
        self.assertIn("completeDumpHeaders=0", output)
        self.assertNotIn("status=DECLARED", output)
        status, output = run_main(capture(component_lines(), complete=False))
        self.assertEqual(status, 2)
        self.assertIn("INPUT_ERROR missingCompletionMarker=1", output)
        self.assertNotIn("RGD_METAPOOL status=DECLARED", output)

    def test_nonzero_title_and_zero_index_are_not_native_candidates(self):
        for title, index in ((1, 1), (0, 0)):
            with self.subTest(title=title, index=index):
                status, output = run_main(capture(component_lines(title=title, index=index)))
                self.assertEqual(status, 4)
                self.assertIn("eligibility=NOT_NATIVE_CANDIDATE", output)
                self.assertNotIn("status=DECLARED", output)

    def test_fields_from_different_files_are_never_combined(self):
        first = "METAPOOL_LOG_FILE_BEGIN ordinal=1\nItemCount: 10\nMemoryUsage: 100 bytes\n"
        first += entry("IAP_RGD_COMPONENT_NAME", "RouteGuidanceDisplayComponent")
        first += "METAPOOL_LOG_FILE_END ordinal=1\n"
        second = "METAPOOL_LOG_FILE_BEGIN ordinal=2\nItemCount: 10\nMemoryUsage: 100 bytes\n"
        second += "".join(entry(name, value) for name, value in VALUES.items())
        second += "METAPOOL_LOG_FILE_END ordinal=2\n" + MODULE.COMPLETE_MARKER + "\n"
        status, output = run_main(first + second)
        self.assertEqual(status, 4)
        self.assertNotIn("status=DECLARED", output)

    def test_unknown_rgd_name_cannot_supply_a_known_field(self):
        body = component_lines(changes={"IAP_RGD_MAXMANEUVERCAPACITY": "MALFORMED"})
        body += entry("IAP_RGD_PRIVATE_SECRET_NAME", "DO_NOT_ECHO")
        status, output = run_main(capture(body))
        self.assertEqual(status, 4)
        self.assertIn("unknownRgdEntries=1", output)
        self.assertNotIn("IAP_RGD_PRIVATE_SECRET_NAME", output)
        self.assertNotIn("DO_NOT_ECHO", output)

    def test_sensitive_input_never_appears_in_output(self):
        secrets = ["WMWJZ9109P2S94426", "52.3676,4.9041", "WIRELESS_SECRET", "SECRET_SERIAL"]
        body = component_lines(name="RouteGuidanceDisplayComponent")
        body += "prefix " + " ".join(secrets) + "\n"
        body += entry("IAP_RGD_COMPONENT_NAME", "SECRET_SERIAL", index=2)
        status, output = run_main(capture(body))
        self.assertEqual(status, 0)
        for secret in secrets:
            self.assertNotIn(secret, output)

    def test_match_limit_and_orphan_memory_are_only_diagnostics(self):
        text = capture(component_lines()).replace(
            "METAPOOL_LOG_FILE_END ordinal=1",
            "METAPOOL_MATCH_LIMIT_REACHED\nMETAPOOL_LOG_FILE_END ordinal=1",
        )
        text = "MemoryUsage: 1 bytes\n" + text
        status, output = run_main(text)
        self.assertEqual(status, 0)
        self.assertIn("matchLimitReached=1", output)
        self.assertIn("orphanHeaders=1", output)


if __name__ == "__main__":
    unittest.main()
