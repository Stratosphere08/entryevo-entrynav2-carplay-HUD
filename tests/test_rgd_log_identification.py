import contextlib
import importlib.util
import io
from pathlib import Path
import sys
import unittest

TOOLS = Path(__file__).parents[1] / "tools"
sys.path.insert(0, str(TOOLS))

PREFLIGHT_PATH = TOOLS / "rgd_identification_preflight.py"
PREFLIGHT_SPEC = importlib.util.spec_from_file_location(
    "rgd_identification_preflight", PREFLIGHT_PATH
)
PREFLIGHT = importlib.util.module_from_spec(PREFLIGHT_SPEC)
sys.modules[PREFLIGHT_SPEC.name] = PREFLIGHT
PREFLIGHT_SPEC.loader.exec_module(PREFLIGHT)

MODULE_PATH = TOOLS / "rgd_log_identification.py"
SPEC = importlib.util.spec_from_file_location("rgd_log_identification", MODULE_PATH)
MODULE = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = MODULE
SPEC.loader.exec_module(MODULE)


def tlv(parameter_id, payload=b""):
    return (len(payload) + 4).to_bytes(2, "big") + parameter_id.to_bytes(2, "big") + payload


def rgd_group(component_id=0x0F0E, capabilities=None, extra_inner=b""):
    inner = tlv(0, component_id.to_bytes(2, "big"))
    inner += tlv(1, PREFLIGHT.COMPONENT_NAME.encode("ascii") + b"\x00")
    for parameter_id, value in (capabilities or {}).items():
        inner += tlv(parameter_id, value.to_bytes(2, "big"))
    inner += extra_inner
    return tlv(30, inner)


def packet(body=b"", message_id=MODULE.IDENTIFICATION_MESSAGE_ID, declared_length=None):
    length = len(body) + 6 if declared_length is None else declared_length
    data = b"\x40\x40" + length.to_bytes(2, "big") + message_id.to_bytes(2, "big") + body
    return "prefix ThreadSendPacket -> [" + ",".join(f"{value:02X}" for value in data) + "]\n"


def truncated_packet(full_body, logged_body):
    data = (
        b"\x40\x40"
        + (len(full_body) + 6).to_bytes(2, "big")
        + MODULE.IDENTIFICATION_MESSAGE_ID.to_bytes(2, "big")
        + logged_body
    )
    return "prefix ThreadSendPacket -> [" + ",".join(f"{value:02X}" for value in data) + "\n"


def capture(*lines):
    return "".join(lines) + MODULE.COMPLETE_MARKER + "\n"


def run_main(text, require_complete=True):
    argv = ["--require-complete"] if require_complete else []
    output = io.StringIO()
    with contextlib.redirect_stdout(output):
        status = MODULE.main(argv, stdin=io.StringIO(text))
    return status, output.getvalue()


class RgdLogIdentificationTests(unittest.TestCase):
    def test_full_length_first_group_30_declaration(self):
        capabilities = {2: 64, 3: 128, 4: 256, 5: 320, 6: 8}
        body = tlv(1, b"unrelated") + rgd_group(
            capabilities=capabilities, extra_inner=tlv(99, b"private")
        )
        status, output = run_main(capture(packet(body)))
        self.assertEqual(status, 0)
        self.assertIn("RGD_GROUP30 status=DECLARED count=1", output)
        self.assertIn("componentID=0x0f0e", output)
        self.assertIn("maxGuidanceManeuverCapacity=8", output)
        self.assertIn("unknownParameterIDs=99", output)

    def test_sparse_group_and_multiple_identification_messages(self):
        first = packet(rgd_group(component_id=1))
        second = packet(rgd_group(component_id=0xFFFF, capabilities={6: 0}))
        status, output = run_main(capture(first, second))
        self.assertEqual(status, 0)
        self.assertIn("identificationMessages=2", output)
        self.assertIn("componentID=0x0001", output)
        self.assertIn("componentID=0xffff", output)
        self.assertIn("maxGuidanceManeuverCapacity=0", output)
        self.assertIn("RGD_GROUP30 status=DECLARED count=2", output)

    def test_complete_group_30_is_recovered_from_truncated_log_line(self):
        group = rgd_group(capabilities={6: 8})
        full_body = group + tlv(1, b"later-private-data" * 10)
        status, output = run_main(capture(truncated_packet(full_body, group)))
        self.assertEqual(status, 0)
        self.assertIn("truncatedIdentificationMessages=1", output)
        self.assertIn("RGD_GROUP30 status=DECLARED count=1", output)
        self.assertIn("maxGuidanceManeuverCapacity=8", output)
        self.assertNotIn("later-private-data", output)

    def test_group_30_cut_inside_tuple_remains_unverified(self):
        group = rgd_group()
        status, output = run_main(capture(truncated_packet(group, group[:10])))
        self.assertEqual(status, 4)
        self.assertIn("status=HEADER_OBSERVED_DETAILS_INCOMPLETE", output)
        self.assertIn("trailingGroupID=0x001e", output)
        self.assertNotIn("NOT_DECLARED_IN_CAPTURED_IDENTIFICATION", output)
        self.assertNotIn("status=DECLARED", output)

    def test_partial_group_30_recovers_only_complete_required_fields(self):
        group = rgd_group(capabilities={6: 8})
        status, output = run_main(capture(truncated_packet(group, group[:46])))
        self.assertEqual(status, 0)
        self.assertIn("partialGroup30Recovered=1", output)
        self.assertIn("componentID=0x0f0e", output)
        self.assertIn("RGD_GROUP30 status=DECLARED count=1", output)
        self.assertIn("Capabilities beyond the log truncation point remain unknown", output)
        self.assertNotIn("maxGuidanceManeuverCapacity=8", output)

    def test_repeated_polling_packet_is_counted_once(self):
        repeated = packet(rgd_group())
        status, output = run_main(capture(repeated, repeated, repeated))
        self.assertEqual(status, 0)
        self.assertIn("identificationMessages=1", output)
        self.assertIn("RGD_GROUP30 status=DECLARED count=1", output)

    def test_non_identification_message_is_ignored(self):
        status, output = run_main(capture(packet(tlv(30, b"hidden"), message_id=0x1234)))
        self.assertEqual(status, 4)
        self.assertIn("NO_IDENTIFICATION_INFORMATION_CAPTURED", output)
        self.assertNotIn("hidden", output)

    def test_identification_without_group_30_has_distinct_result(self):
        status, output = run_main(capture(packet(tlv(1, b"other"))))
        self.assertEqual(status, 3)
        self.assertIn("NOT_DECLARED_IN_CAPTURED_IDENTIFICATION", output)
        self.assertIn("only to the captured connection", output)

    def test_empty_truncated_and_wrong_length_packets_are_rejected(self):
        cases = {
            "empty": "ThreadSendPacket -> []\n",
            "truncated": "ThreadSendPacket -> [40,40,00]\n",
            "bad magic": packet(b"").replace("[40,40,", "[41,40,"),
            "invalid token": "ThreadSendPacket -> [40,40,00,08,1D,01,00,02,...]\n",
            "wrong length": packet(rgd_group(), declared_length=6),
        }
        for name, line in cases.items():
            with self.subTest(name=name):
                status, output = run_main(capture(line))
                self.assertEqual(status, 2)
                self.assertIn("INPUT_ERROR", output)
                if name == "invalid token":
                    self.assertIn("invalidTokenIndex=8", output)
                    self.assertIn("invalidTokenWidth=3", output)
                    self.assertIn("parsedPrefixBytes=8", output)
                    self.assertIn("isEllipsis=1", output)
                    self.assertNotIn("00,02,...", output)
                if name == "wrong length":
                    self.assertIn("lastDeclaredLength=6", output)
                    self.assertIn("lastLoggedBytes=50", output)
                    self.assertIn("lastMessageID=0x1d01", output)

    def test_missing_completion_marker_is_not_an_empty_capture(self):
        status, output = run_main(packet(rgd_group()), require_complete=True)
        self.assertEqual(status, 2)
        self.assertIn("missingCompletionMarker=1", output)
        self.assertNotIn("RGD_GROUP30 status=DECLARED", output)

    def test_invalid_group_30_is_rejected_without_raw_dump(self):
        invalid = tlv(30, b"\x00")
        status, output = run_main(capture(packet(invalid)))
        self.assertEqual(status, 2)
        self.assertIn("invalidIdentificationMessages=1", output)
        self.assertNotIn("00,06", output)

    def test_output_does_not_leak_raw_hex_identity_or_location_fields(self):
        sensitive_text = "SECRET_SERIAL 52.3676,4.9041"
        unrelated = tlv(1, sensitive_text.encode("ascii"))
        text = capture(packet(unrelated + rgd_group()), packet(b"WIRELESS_SECRET", message_id=7))
        status, output = run_main(text)
        self.assertEqual(status, 0)
        self.assertNotIn("SECRET_SERIAL", output)
        self.assertNotIn("52.3676", output)
        self.assertNotIn("WIRELESS_SECRET", output)
        self.assertNotRegex(output, r"(?:[0-9A-F]{2},){3}")


if __name__ == "__main__":
    unittest.main()
