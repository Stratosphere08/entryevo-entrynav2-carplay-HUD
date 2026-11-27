import importlib.util
import unittest
from pathlib import Path

MODULE_PATH = Path(__file__).parents[1] / "tools" / "redact_survey.py"
SPEC = importlib.util.spec_from_file_location("redact_survey", MODULE_PATH)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


class RedactionTests(unittest.TestCase):
    def test_private_fields_are_redacted(self):
        text = (
            "ssid=MyCarWiFi psk=secret123 "
            "VIN WMWXR9109KTF02711 MAC 12:34:56:ab:cd:ef"
        )
        result, counts = MODULE.redact(text)
        self.assertNotIn("MyCarWiFi", result)
        self.assertNotIn("secret123", result)
        self.assertNotIn("WMWXR9109KTF02711", result)
        self.assertNotIn("12:34:56:ab:cd:ef", result)
        self.assertEqual(counts["credential"], 1)
        self.assertEqual(counts["wifi-name"], 1)
        self.assertEqual(counts["bmw-vin"], 1)
        self.assertEqual(counts["mac-address"], 1)

    def test_technical_output_is_preserved(self):
        text = "root@xse-j6-apn-entryevo 169.254.1.0 HUD_Terminal 0x82"
        result, _ = MODULE.redact(text)
        self.assertEqual(result, text)


if __name__ == "__main__":
    unittest.main()
