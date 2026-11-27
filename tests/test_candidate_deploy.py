import os
from pathlib import Path
import re
import subprocess
import tempfile
import textwrap
import unittest


ROOT = Path(__file__).resolve().parents[1]
PACKAGE = ROOT / "dist" / "entryevo-guidance-candidate"


class CandidateDeployTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.bin = self.root / "bin"
        self.bin.mkdir()
        self.record = self.root / "calls"
        for name in ("shasum", "ssh", "scp"):
            self.command(name)
        self.env = os.environ.copy()
        self.env.update({
            "PATH": str(self.bin) + ":/usr/bin:/bin",
            "ENTRYEVO_DEPLOY_RECORD": str(self.record),
        })

    def tearDown(self):
        self.temp.cleanup()

    def command(self, name):
        path = self.bin / name
        path.write_text("#!/bin/sh\nset -eu\n" + textwrap.dedent(r'''
            {
              printf '%s' "$(basename "$0")"
              for argument in "$@"; do printf ' <%s>' "$argument"; done
              printf '\n'
            } >>"$ENTRYEVO_DEPLOY_RECORD"
            if [ "$(basename "$0")" = shasum ] && [ "${3:-}" != -c ]; then
              /usr/bin/shasum "$@"
              exit 0
            fi
            if [ "$(basename "$0")" = scp ] && [ "${FAKE_SCP_FAIL:-0}" = 1 ]; then
              exit 1
            fi
            if [ "$(basename "$0")" = ssh ]; then
              if [ "${FAKE_SSH_ACTIVATION_FAIL:-0}" = 1 ]; then
                case "$*" in
                  *activate.sh*|*resume-hud.sh*) exit 42 ;;
                esac
              fi
              case "$*" in
                *"cat '/opt/app/usr/MediaPlayer/bin/CARPLAY'"*)
                  cat "$ENTRYEVO_TEST_FACTORY_STREAM"
                  ;;
              esac
            fi
            exit 0
        '''))
        path.chmod(0o755)

    def run_deploy(self, env=None, mode="observe"):
        merged = self.env.copy()
        if env:
            merged.update(env)
        return subprocess.run(
            ["sh", str(PACKAGE / "deploy.sh"), mode, "root@example"],
            env=merged, text=True, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE)

    def calls(self, name):
        if not self.record.exists():
            return []
        return [line for line in self.record.read_text().splitlines()
                if line.startswith(name + " ")]

    def test_library_upload_uses_new_inode_then_atomic_rename(self):
        result = self.run_deploy()
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        uploads = self.calls("scp")
        self.assertEqual(3, len(uploads))
        upload = uploads[0]
        helper_upload = uploads[1]
        helpers = uploads[2]
        match = re.search(
            r"<root@example:(/tmp/entryevo-guidance/\.libentryevo_guidance\.so\.\d+\.new)>",
            upload)
        self.assertIsNotNone(match, upload)
        remote_upload = match.group(1)
        self.assertIn("/libentryevo_guidance.so>", upload)
        self.assertNotIn("/activate.sh>", upload)
        self.assertNotIn("<root@example:/tmp/entryevo-guidance/>", upload)
        helper_match = re.search(
            r"<root@example:(/tmp/entryevo-guidance/\.entryevo-guidance-forwarder\.\d+\.new)>",
            helper_upload)
        self.assertIsNotNone(helper_match, helper_upload)
        self.assertIn("/entryevo-guidance-forwarder>", helper_upload)
        self.assertNotIn("/activate.sh>", helper_upload)
        self.assertIn("/activate.sh>", helpers)
        self.assertIn("/service-control.sh>", helpers)
        self.assertNotIn("/libentryevo_guidance.so>", helpers)
        self.assertIn("<root@example:/tmp/entryevo-guidance/>", helpers)

        ssh = self.calls("ssh")
        self.assertEqual(2, len(ssh))
        activation = ssh[-1]
        move = "mv -f '%s' '/tmp/entryevo-guidance/libentryevo_guidance.so'" % remote_upload
        helper_move = "mv -f '%s' '/tmp/entryevo-guidance/entryevo-guidance-forwarder'" % helper_match.group(1)
        self.assertIn(move, activation)
        self.assertIn(helper_move, activation)
        self.assertLess(activation.index(move),
                        activation.index("/tmp/entryevo-guidance/activate.sh"))
        self.assertLess(activation.index(helper_move),
                        activation.index("/tmp/entryevo-guidance/activate.sh"))

    def test_failed_library_upload_never_reaches_activation(self):
        result = self.run_deploy({"FAKE_SCP_FAIL": "1"})
        self.assertNotEqual(0, result.returncode)
        self.assertEqual(1, len(self.calls("scp")))
        ssh = self.calls("ssh")
        self.assertEqual(1, len(ssh))
        self.assertNotIn("activate.sh", ssh[0])

    def test_hud_uses_saved_mac_baseline(self):
        reference = ROOT / "analysis" / "20261123-160608-04-cinemo-core" / \
            "phase21-second-abort" / "opt" / "app" / "usr" / \
            "MediaPlayer" / "bin" / "CARPLAY"
        result = self.run_deploy(
            {"ENTRYEVO_TEST_FACTORY_STREAM": str(reference)}, mode="hud")
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        ssh = self.calls("ssh")
        self.assertIn("cat '/opt/app/usr/MediaPlayer/bin/CARPLAY'", ssh[0])
        activation = ssh[-1]
        self.assertIn("resume-hud.sh", activation)
        self.assertNotIn("activate.sh' 'hud", activation)
        self.assertIn("/resume-hud.sh>", self.calls("scp")[-1])

    def test_changed_factory_stream_fails_before_upload_or_activation(self):
        changed = self.root / "changed-CARPLAY"
        changed.write_bytes(b"not the saved factory executable")
        result = self.run_deploy(
            {"ENTRYEVO_TEST_FACTORY_STREAM": str(changed)}, mode="hud")
        self.assertEqual(3, result.returncode)
        self.assertIn("baseline not reused", result.stderr)
        self.assertEqual([], self.calls("scp"))
        self.assertEqual(1, len(self.calls("ssh")))
        self.assertNotIn("activate.sh", self.calls("ssh")[-1])

    def test_changed_integration_baseline_fails_before_upload(self):
        baseline = self.root / "baseline.conf"
        original = (PACKAGE / "vehicle-baseline.conf").read_text()
        baseline.write_text(re.sub(
            r"integration_sha256=.*", "integration_sha256=" + "2" * 64,
            original, flags=re.MULTILINE))
        result = self.run_deploy(
            {"ENTRYEVO_GUIDANCE_BASELINE": str(baseline)}, mode="hud")
        self.assertEqual(3, result.returncode)
        self.assertIn("staged revalidation", result.stderr)
        self.assertEqual([], self.calls("scp"))
        self.assertEqual([], self.calls("ssh"))

    def test_non_hud_stage_does_not_consume_saved_baseline(self):
        result = self.run_deploy(mode="observe")
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertNotIn("resume-hud.sh' '", self.calls("ssh")[-1])
        self.assertIn("activate.sh' 'observe", self.calls("ssh")[-1])

    def test_activation_failure_retrieves_sanitized_logs_to_mac(self):
        diagnostics = self.root / "diagnostics"
        result = self.run_deploy({
            "FAKE_SSH_ACTIVATION_FAIL": "1",
            "ENTRYEVO_GUIDANCE_DIAG_DIR": str(diagnostics),
        })
        self.assertEqual(42, result.returncode)
        uploads = self.calls("scp")
        self.assertEqual(5, len(uploads))
        self.assertIn(
            "<root@example:/tmp/entryevo-guidance.log>", uploads[-2])
        self.assertIn("<%s>" % (diagnostics / "carplay.log"), uploads[-2])
        self.assertIn(
            "<root@example:/tmp/entryevo-guidance-forwarder.log>", uploads[-1])
        self.assertIn("<%s>" % (diagnostics / "forwarder.log"), uploads[-1])
        self.assertIn(str(diagnostics), result.stderr)


if __name__ == "__main__":
    unittest.main()
