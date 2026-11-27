import importlib.util
import unittest
from pathlib import Path

MODULE_PATH = Path(__file__).parents[1] / "tools" / "sanitize_vmostctl.py"
SPEC = importlib.util.spec_from_file_location("sanitize_vmostctl", MODULE_PATH)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


class SanitizeVmostctlTests(unittest.TestCase):
    def test_control_and_tx4_metadata_are_preserved(self):
        text = (
            "RX: CTRL(0):1a0.82.00.c04.9.060541\n"
            "RX: 0x4 ???(4):1a0.82.00.c04.9.0601780072\n"
        )
        result = MODULE.sanitize(text)
        self.assertIn("channel=0 address=0x1A0", result)
        self.assertIn("channel=4 address=0x1A0", result)
        self.assertIn("payload=060541 payload_handling=retained", result)
        self.assertIn("payload=0601780072 payload_handling=retained", result)

    def test_non_c04_payload_and_raw_text_never_escape(self):
        text = (
            "RX: CTRL(0):1a0.82.00.210.0.53454352455420524f41445f4e414d45\n"
            "unstructured private text SECRET_ROAD_NAME and WMWXR9109KTF02711\n"
        )
        result = MODULE.sanitize(text)
        self.assertIn("function=0x210", result)
        self.assertIn("payload=dropped payload_handling=dropped", result)
        self.assertNotIn("534543524554", result)
        self.assertNotIn("SECRET_ROAD_NAME", result)
        self.assertNotIn("WMWXR9109KTF02711", result)
        self.assertIn("lines.unrecognized_dropped=1", result)

    def test_long_c04_payload_is_bounded(self):
        text = "RX: CTRL(0):1a0.82.00.c04.9.0102030405060708090A0B\n"
        result = MODULE.sanitize(text)
        self.assertIn("payload_len=11 payload=01020304050607 payload_handling=truncated", result)
        self.assertNotIn("08090A0B", result)
        self.assertIn("c04.payloads_truncated=1", result)

    def test_safe_lifecycle_status_is_summarized(self):
        text = (
            "Register Shadow FBlock (82.00)...\n"
            "Waiting to receive 60 messages but MAX 30 seconds\n"
            "Received total of 2 messages\n"
            "Deregister Shadow FBlock (82.00)...\n"
            "Disconnecting from vmostd...\n"
        )
        result = MODULE.sanitize(text)
        self.assertIn("status.register_shadow=0x82.00", result)
        self.assertIn("status.deregister_shadow=0x82.00", result)
        self.assertIn("status.wait_messages=60 status.wait_seconds=30", result)
        self.assertIn("status.received_total=2", result)
        self.assertIn("status.disconnecting=yes", result)

    def test_vmost_error_is_safe_and_does_not_copy_file_path(self):
        text = (
            "Error occurred executing the VMOST function called from file "
            "/private/build/vmostctl.cpp - line: 1234 - Error code: VMOST_ERR_NOT_CONNECTED\n"
        )
        result = MODULE.sanitize(text)
        self.assertIn("status.vmost_error=VMOST_ERR_NOT_CONNECTED", result)
        self.assertIn("status.vmost_error_line=1234", result)
        self.assertNotIn("/private/build/vmostctl.cpp", result)

    def test_malformed_or_partial_message_is_dropped(self):
        text = (
            "RX: CTRL(0):1a0.82.00.c04.9.0\n"
            "RX: SECRET(9):1a0.82.00.c04.9.0601\n"
            "plain secret\n"
        )
        result = MODULE.sanitize(text)
        self.assertEqual(result.count("message count="), 0)
        self.assertIn("messages.recognized=0", result)
        self.assertIn("lines.unrecognized_dropped=3", result)
        self.assertNotIn("plain secret", result)


if __name__ == "__main__":
    unittest.main()
