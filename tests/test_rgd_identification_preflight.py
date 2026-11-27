import contextlib
import importlib.util
import io
from pathlib import Path
import sys
import unittest

MODULE_PATH = Path(__file__).parents[1] / "tools" / "rgd_identification_preflight.py"
SPEC = importlib.util.spec_from_file_location("rgd_identification_preflight", MODULE_PATH)
MODULE = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = MODULE
SPEC.loader.exec_module(MODULE)


def tlv(parameter_id, payload=b""):
    return (len(payload) + 4).to_bytes(2, "big") + parameter_id.to_bytes(2, "big") + payload


def rgd_group(
    component_id=0x0F0E,
    name=MODULE.COMPONENT_NAME,
    capabilities=None,
    extra_inner=b"",
):
    capabilities = capabilities or {}
    inner = bytearray()
    inner += tlv(0, component_id.to_bytes(2, "big"))
    inner += tlv(1, name.encode("ascii") + b"\x00")
    for parameter_id, value in capabilities.items():
        inner += tlv(parameter_id, value.to_bytes(2, "big"))
    inner += extra_inner
    return tlv(30, bytes(inner))


class RgdIdentificationPreflightTests(unittest.TestCase):
    def test_full_declaration_and_unknown_parameters(self):
        capabilities = {2: 64, 3: 128, 4: 256, 5: 320, 6: 8}
        data = (
            tlv(1, b"unrelated outer group")
            + rgd_group(capabilities=capabilities, extra_inner=tlv(99, b"\x01\x02"))
            + tlv(100, b"")
        )
        declarations = MODULE.parse_identification_information(data)
        self.assertEqual(len(declarations), 1)
        declaration = declarations[0]
        self.assertEqual(declaration.component_id, 0x0F0E)
        self.assertEqual(declaration.component_name, MODULE.COMPONENT_NAME)
        self.assertEqual(
            declaration.capabilities,
            {
                "maxCurrentRoadNameLength": 64,
                "maxDestinationNameLength": 128,
                "maxAfterManeuverRoadNameLength": 256,
                "maxManeuverDescriptionLength": 320,
                "maxGuidanceManeuverCapacity": 8,
            },
        )
        self.assertEqual(declaration.unknown_parameter_ids, (99,))

    def test_sparse_declarations_and_duplicate_id_rejection(self):
        data = rgd_group(component_id=1) + rgd_group(component_id=0xFFFF, capabilities={6: 0})
        declarations = MODULE.parse_identification_information(data)
        self.assertEqual([item.component_id for item in declarations], [1, 0xFFFF])
        self.assertEqual(declarations[0].capabilities, {})
        self.assertEqual(declarations[1].capabilities, {"maxGuidanceManeuverCapacity": 0})
        with self.assertRaisesRegex(MODULE.RgdFormatError, "duplicate Group 30"):
            MODULE.parse_identification_information(rgd_group() + rgd_group())

    def test_malformed_inputs_are_rejected(self):
        missing_id = tlv(30, tlv(1, MODULE.COMPONENT_NAME.encode("ascii") + b"\x00"))
        missing_name = tlv(30, tlv(0, b"\x00\x01"))
        bad_id_length = tlv(30, tlv(0, b"\x01") + tlv(1, b"RouteGuidanceDisplayComponent\x00"))
        zero_id = rgd_group(component_id=0)
        unterminated_name = tlv(30, tlv(0, b"\x00\x01") + tlv(1, b"name"))
        embedded_nul = tlv(30, tlv(0, b"\x00\x01") + tlv(1, b"a\x00b\x00"))
        wrong_name = rgd_group(name="WrongComponent")
        bad_capability_length = tlv(
            30,
            tlv(0, b"\x00\x01")
            + tlv(1, MODULE.COMPONENT_NAME.encode("ascii") + b"\x00")
            + tlv(2, b"\x01"),
        )
        duplicate_parameter = tlv(
            30,
            tlv(0, b"\x00\x01")
            + tlv(0, b"\x00\x02")
            + tlv(1, MODULE.COMPONENT_NAME.encode("ascii") + b"\x00"),
        )
        malformed = {
            "outer truncated header": b"\x00",
            "outer length below header": b"\x00\x03\x00\x1e",
            "outer truncated payload": b"\x00\x05\x00\x01",
            "inner truncated header": tlv(30, b"\x00"),
            "missing ID": missing_id,
            "missing name": missing_name,
            "ID length": bad_id_length,
            "zero ID": zero_id,
            "unterminated name": unterminated_name,
            "embedded NUL": embedded_nul,
            "wrong name": wrong_name,
            "capability length": bad_capability_length,
            "duplicate parameter": duplicate_parameter,
        }
        for name, data in malformed.items():
            with self.subTest(name=name):
                with self.assertRaises(MODULE.RgdFormatError):
                    MODULE.parse_identification_information(data)

    def test_no_group_is_evidence_gap_not_unsupported(self):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            result = MODULE.main(["--hex", tlv(1, b"other").hex()])
        self.assertEqual(result, 3)
        self.assertIn("NO_RGD_DECLARATION", output.getvalue())
        self.assertIn("does not prove", output.getvalue())

    def test_candidate_conflict_and_available_results(self):
        data_hex = rgd_group(component_id=0x0F0E).hex()
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            conflict = MODULE.main(["--hex", data_hex, "--candidate-id", "0x0f0e"])
        self.assertEqual(conflict, 1)
        self.assertIn("CANDIDATE_CONFLICT", output.getvalue())

        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            occupied = MODULE.main(
                ["--hex", data_hex, "--candidate-id", "1", "--occupied-id", "1"]
            )
        self.assertEqual(occupied, 1)

        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            available = MODULE.main(["--hex", data_hex, "--candidate-id", "1"])
        self.assertEqual(available, 0)
        self.assertIn("CANDIDATE_AVAILABLE: 0x0001", output.getvalue())
        self.assertIn("Group30+explicit-occupied-IDs", output.getvalue())

    def test_bad_hex_returns_input_error(self):
        for value in ["", "0", "xyz"]:
            with self.subTest(value=value):
                with contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(MODULE.main(["--hex", value]), 2)


if __name__ == "__main__":
    unittest.main()
