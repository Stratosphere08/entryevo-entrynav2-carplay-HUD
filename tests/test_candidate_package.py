import os
from pathlib import Path
import subprocess
import tempfile
import textwrap
import unittest


ROOT = Path(__file__).resolve().parents[1]
PACKAGE = ROOT / "dist" / "entryevo-guidance-candidate"
FACTORY_EXE = "/opt/app/usr/MediaPlayer/bin/CARPLAY"


class CandidatePackageTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.base = self.root / "candidate"
        self.dropin = self.root / "dropin"
        self.state = self.root / "state"
        self.proc = self.root / "proc"
        self.bin = self.root / "bin"
        for directory in (self.base, self.dropin, self.state, self.proc, self.bin):
            directory.mkdir()
        (self.base / "libentryevo_guidance.so").write_bytes(b"host-test-placeholder")
        (self.base / "entryevo-guidance-forwarder").write_bytes(b"host-test-forwarder")
        self._write_fake_commands()
        self.env = os.environ.copy()
        self.env.update({
            "ENTRYEVO_GUIDANCE_ROOT": str(self.base),
            "ENTRYEVO_GUIDANCE_DROPIN_DIR": str(self.dropin),
            "ENTRYEVO_GUIDANCE_STABLE_SECONDS": "0",
            "ENTRYEVO_GUIDANCE_STOP_ATTEMPTS": "2",
            "ENTRYEVO_GUIDANCE_PREFLIGHT_ATTEMPTS": "2",
            "ENTRYEVO_GUIDANCE_LOG": str(self.root / "candidate.log"),
            "ENTRYEVO_SYSTEMCTL": str(self.bin / "systemctl"),
            "ENTRYEVO_FORWARDER_SERVICE": "entryevo-guidance-forwarder.service",
            "ENTRYEVO_FORWARDER_UNIT": str(self.root / "entryevo-guidance-forwarder.service"),
            "ENTRYEVO_PIDOF": str(self.bin / "pidof"),
            "ENTRYEVO_KILL": str(self.bin / "kill"),
            "ENTRYEVO_READLINK": str(self.bin / "readlink"),
            "ENTRYEVO_SHA256SUM": str(self.bin / "sha256sum"),
            "ENTRYEVO_SLEEP": str(self.bin / "sleep"),
            "ENTRYEVO_PROC_ROOT": str(self.proc),
            "ENTRYEVO_CARPLAY_EXE": FACTORY_EXE,
            "FAKE_SYSTEMCTL_STATE": str(self.state),
            "FAKE_PROC_ROOT": str(self.proc),
        })
        self.config = self.dropin / "zz-entryevo-guidance.conf"
        self.set_pids("4242")

    def tearDown(self):
        self.temp.cleanup()

    def _command(self, name, body):
        path = self.bin / name
        path.write_text("#!/bin/sh\nset -eu\n" + textwrap.dedent(body))
        path.chmod(0o755)

    def _write_fake_commands(self):
        self._command("systemctl", r'''
            command_name=${1:-}
            printf '%s\n' "$*" >>"$FAKE_SYSTEMCTL_STATE/calls"
            case "$command_name" in
              daemon-reload)
                ;;
              stop)
                if [ "${2:-}" = "$ENTRYEVO_FORWARDER_SERVICE" ]; then
                  printf 'inactive\n' >"$FAKE_SYSTEMCTL_STATE/forwarder"
                fi
                ;;
              start)
                if [ "${2:-}" = "$ENTRYEVO_FORWARDER_SERVICE" ]; then
                  printf 'active\n' >"$FAKE_SYSTEMCTL_STATE/forwarder"
                  exit 0
                fi
                count=0
                [ ! -f "$FAKE_SYSTEMCTL_STATE/starts" ] || count=$(cat "$FAKE_SYSTEMCTL_STATE/starts")
                count=$((count + 1))
                printf '%s\n' "$count" >"$FAKE_SYSTEMCTL_STATE/starts"
                if [ "${FAKE_START_ALWAYS_FAIL:-0}" = 1 ]; then
                  exit 1
                fi
                if [ "${FAKE_START_FAIL:-0}" = 1 ] && [ -f "$ENTRYEVO_GUIDANCE_DROPIN_DIR/zz-entryevo-guidance.conf" ]; then
                  exit 1
                fi
                printf '%s\n' "${FAKE_NEW_PID:-4242}" >"$FAKE_SYSTEMCTL_STATE/pids"
                if [ "${FAKE_RESUME_LOG:-0}" = 1 ] && \
                   grep -q 'ENTRYEVO_GUIDANCE_MODE=receive' "$ENTRYEVO_GUIDANCE_DROPIN_DIR/zz-entryevo-guidance.conf"; then
                  {
                    echo 'runtime ready; configured staged mode'
                    echo 'identify status=0 ready=1 session=1 old=786 new=882'
                    if [ "${FAKE_RESUME_DECODE:-1}" = 1 ]; then
                      echo 'decode id=5201 status=0 type=0 distance_m=0 distance_text= unit=0 road_bytes=0 output=0 udp=1'
                    fi
                  } >>"$ENTRYEVO_GUIDANCE_LOG"
                fi
                ;;
              is-active)
                if [ "${2:-}" = "$ENTRYEVO_FORWARDER_SERVICE" ]; then
                  state=$(cat "$FAKE_SYSTEMCTL_STATE/forwarder" 2>/dev/null || echo inactive)
                  printf '%s\n' "$state"
                  [ "$state" = active ]
                  exit $?
                fi
                printf '%s\n' "${FAKE_ACTIVE:-active}"
                [ "${FAKE_ACTIVE:-active}" = active ]
                ;;
              show)
                if [ "${FAKE_UNSTABLE:-0}" = 1 ] && [ -f "$ENTRYEVO_GUIDANCE_DROPIN_DIR/zz-entryevo-guidance.conf" ]; then
                  count=0
                  [ ! -f "$FAKE_SYSTEMCTL_STATE/shows" ] || count=$(cat "$FAKE_SYSTEMCTL_STATE/shows")
                  count=$((count + 1))
                  printf '%s\n' "$count" >"$FAKE_SYSTEMCTL_STATE/shows"
                  if [ "$count" -eq 1 ]; then echo MainPID=1111; else echo MainPID=2222; fi
                elif [ -s "$FAKE_SYSTEMCTL_STATE/pids" ]; then
                  set -- $(cat "$FAKE_SYSTEMCTL_STATE/pids")
                  echo "MainPID=${1:-0}"
                else
                  echo MainPID=0
                fi
                ;;
              *) exit 2 ;;
            esac
        ''')
        self._command("pidof", r'''
            [ "${1:-}" = CARPLAY ] || exit 2
            if [ -s "$FAKE_SYSTEMCTL_STATE/pids" ]; then
              cat "$FAKE_SYSTEMCTL_STATE/pids"
              exit 0
            fi
            exit 1
        ''')
        self._command("kill", r'''
            printf '%s\n' "$*" >>"$FAKE_SYSTEMCTL_STATE/kill-calls"
            [ "${1:-}" = -TERM ] || exit 64
            shift
            [ "$#" -gt 0 ] || exit 64
            remaining=""
            for current in $(cat "$FAKE_SYSTEMCTL_STATE/pids" 2>/dev/null || true); do
              keep=1
              for target in "$@"; do
                if [ "$current" = "$target" ]; then
                  keep=0
                  for stubborn in ${FAKE_STUBBORN_PIDS:-}; do
                    if [ "$current" = "$stubborn" ]; then keep=1; fi
                  done
                fi
              done
              if [ "$keep" = 1 ]; then remaining="$remaining $current"; fi
            done
            printf '%s\n' "$remaining" >"$FAKE_SYSTEMCTL_STATE/pids"
        ''')
        self._command("readlink", r'''
            directory=${1%/*}
            pid=${directory##*/}
            target="$FAKE_PROC_ROOT/$pid/exe-target"
            [ -f "$target" ] || exit 1
            cat "$target"
        ''')
        self._command("sleep", "exit 0\n")
        self._command("sha256sum", r'''
            printf '%s  %s\n' "${FAKE_CARPLAY_SHA256:-b04226e8199a47fef297951525f21facf95636e3d9cf4b38defc461f8fc89199}" "$1"
        ''')

    def set_pids(self, pids, executable=FACTORY_EXE):
        (self.state / "pids").write_text(pids + "\n")
        for pid in pids.split():
            directory = self.proc / pid
            directory.mkdir(exist_ok=True)
            (directory / "exe-target").write_text(executable + "\n")
            (directory / "maps").write_text(
                "/tmp/entryevo-guidance/libentryevo_guidance.so\n")

    def run_script(self, name, *args, env=None, expect=0):
        merged = self.env.copy()
        if env:
            merged.update(env)
        result = subprocess.run(
            ["sh", str(PACKAGE / name), *args], env=merged,
            text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.assertEqual(expect, result.returncode, result.stdout + result.stderr)
        return result

    def read_state(self, name):
        path = self.state / name
        return path.read_text() if path.exists() else ""

    def test_observe_activation_and_dropin(self):
        result = self.run_script("activate.sh", "observe")
        self.assertIn("ACTIVE mode=observe pid=4242", result.stdout)
        config = self.config.read_text()
        self.assertIn("Environment=LD_PRELOAD=", config)
        self.assertIn("Environment=ENTRYEVO_GUIDANCE_MODE=observe", config)
        self.assertIn("Environment=ENTRYEVO_RGD_COMPONENT=0x0f0e", config)
        self.assertEqual(0o755, self.base.stat().st_mode & 0o777)
        self.assertEqual(0o644, (self.base / "libentryevo_guidance.so").stat().st_mode & 0o777)
        self.assertEqual(0o755, (self.base / "entryevo-guidance-forwarder").stat().st_mode & 0o777)
        self.assertFalse(Path(self.env["ENTRYEVO_FORWARDER_UNIT"]).exists())
        self.assertEqual("1\n", self.read_state("starts"))
        self.assertEqual("-TERM 4242\n", self.read_state("kill-calls"))
        self.assertIn("stop CARPLAY\n", self.read_state("calls"))
        self.assertNotIn("restart CARPLAY\n", self.read_state("calls"))

    def test_stage_gates_and_explicit_confirmation(self):
        self.run_script("activate.sh", "declare", expect=3)
        self.assertFalse(self.config.exists())
        self.run_script("mark-pass.sh", "observe", expect=2)
        self.run_script("mark-pass.sh", "observe", "--confirm")
        self.run_script("activate.sh", "declare")
        self.run_script("activate.sh", "receive", expect=3)
        self.run_script("mark-pass.sh", "declare", "--confirm")
        self.run_script("activate.sh", "receive")
        self.run_script("activate.sh", "hud", expect=3)
        self.run_script("mark-pass.sh", "receive", "--confirm")
        self.run_script("activate.sh", "hud")
        self.assertIn("ENTRYEVO_GUIDANCE_MODE=hud", self.config.read_text())
        unit = Path(self.env["ENTRYEVO_FORWARDER_UNIT"])
        self.assertIn("ExecStart=", unit.read_text())
        self.assertIn(
            "Environment=LD_LIBRARY_PATH=/usr/lib:/usr/local/lib\n",
            unit.read_text())
        self.assertIn("start entryevo-guidance-forwarder.service\n",
                      self.read_state("calls"))
        self.assertEqual("active\n", self.read_state("forwarder"))

    def test_leaving_hud_stops_forwarder_and_removes_unit(self):
        self.run_script("mark-pass.sh", "observe", "--confirm")
        self.run_script("mark-pass.sh", "declare", "--confirm")
        self.run_script("mark-pass.sh", "receive", "--confirm")
        self.run_script("activate.sh", "hud")
        self.run_script("activate.sh", "receive")
        self.assertEqual("inactive\n", self.read_state("forwarder"))
        self.assertFalse(Path(self.env["ENTRYEVO_FORWARDER_UNIT"]).exists())
        self.assertIn("stop entryevo-guidance-forwarder.service\n",
                      self.read_state("calls"))

    def test_start_failure_automatically_restores_stock(self):
        self.run_script("activate.sh", "observe", env={"FAKE_START_FAIL": "1"}, expect=1)
        self.assertFalse(self.config.exists())
        self.assertFalse((self.base / "current-mode").exists())
        self.assertEqual("2\n", self.read_state("starts"))

    def test_unstable_pid_automatically_restores_stock(self):
        self.run_script("activate.sh", "observe", env={"FAKE_UNSTABLE": "1"}, expect=1)
        self.assertFalse(self.config.exists())
        self.assertEqual("2\n", self.read_state("starts"))

    def test_inactive_service_automatically_restores_stock(self):
        self.run_script("activate.sh", "observe", env={"FAKE_ACTIVE": "failed"}, expect=1)
        self.assertFalse(self.config.exists())
        self.assertEqual("2\n", self.read_state("starts"))

    def test_repeated_rollback_clears_markers(self):
        self.run_script("activate.sh", "observe")
        self.run_script("mark-pass.sh", "observe", "--confirm")
        self.run_script("rollback.sh")
        self.run_script("rollback.sh")
        self.assertFalse(self.config.exists())
        self.assertFalse((self.base / "stage0.ok").exists())
        self.assertEqual("3\n", self.read_state("starts"))
        self.assertNotIn("restart CARPLAY\n", self.read_state("calls"))

    def test_stubborn_old_process_fails_closed_without_start(self):
        result = self.run_script(
            "activate.sh", "observe",
            env={"FAKE_STUBBORN_PIDS": "4242"}, expect=1)
        self.assertIn("no new instance was started", result.stderr)
        self.assertFalse(self.config.exists())
        self.assertFalse((self.base / "current-mode").exists())
        self.assertEqual("", self.read_state("starts"))
        self.assertEqual(2, len(self.read_state("kill-calls").splitlines()))

    def test_multiple_old_pids_are_verified_and_signalled(self):
        self.set_pids("4242 4343")
        self.run_script("activate.sh", "observe")
        self.assertEqual(
            "-TERM 4242\n-TERM 4343\n", self.read_state("kill-calls"))
        self.assertEqual("1\n", self.read_state("starts"))

    def test_wrong_executable_is_never_signalled_or_replaced(self):
        self.set_pids("4242", executable="/usr/bin/not-carplay")
        result = self.run_script("activate.sh", "observe", expect=1)
        self.assertIn("not verified factory CARPLAY", result.stderr)
        self.assertEqual("", self.read_state("kill-calls"))
        self.assertEqual("", self.read_state("starts"))
        self.assertFalse(self.config.exists())

    def test_rollback_terminates_candidate_before_stock_start(self):
        self.run_script("activate.sh", "observe")
        self.set_pids("5555")
        self.run_script("rollback.sh")
        self.assertEqual(
            "-TERM 4242\n-TERM 5555\n", self.read_state("kill-calls"))
        self.assertEqual("2\n", self.read_state("starts"))

    def test_rollback_stubborn_candidate_does_not_start_stock(self):
        self.run_script("activate.sh", "observe")
        self.set_pids("5555")
        self.run_script(
            "rollback.sh", env={"FAKE_STUBBORN_PIDS": "5555"}, expect=1)
        self.assertEqual("1\n", self.read_state("starts"))
        self.assertFalse(self.config.exists())

    def test_activation_without_old_process_does_not_signal(self):
        self.set_pids("")
        self.run_script("activate.sh", "observe")
        self.assertEqual("", self.read_state("kill-calls"))
        self.assertEqual("1\n", self.read_state("starts"))

    def test_resume_restores_receive_baseline_and_requires_fresh_evidence(self):
        log = Path(self.env["ENTRYEVO_GUIDANCE_LOG"])
        log.write_text(
            "runtime ready; configured staged mode\n"
            "identify status=0 ready=1 session=1 old=1 new=2\n"
            "decode id=5201 status=0 type=0 distance_m=0 distance_text= "
            "unit=0 road_bytes=0 output=0 layout=0 drawn=0 most=\n")
        result = self.run_script(
            "resume-hud.sh", env={"FAKE_RESUME_LOG": "1"})
        self.assertIn("RESUME preflight=passed", result.stdout)
        self.assertIn("ACTIVE mode=hud", result.stdout)
        self.assertEqual("hud", (self.base / "current-mode").read_text().strip())
        self.assertEqual("2\n", self.read_state("starts"))
        for marker in ("stage0.ok", "stage1.ok", "stage2.ok"):
            self.assertEqual(
                "confirmed=mac-baseline\n", (self.base / marker).read_text())
        self.assertFalse((self.base / "stage3.ok").exists())

    def test_resume_without_fresh_route_never_enables_hud(self):
        result = self.run_script(
            "resume-hud.sh",
            env={"FAKE_RESUME_LOG": "1", "FAKE_RESUME_DECODE": "0"}, expect=4)
        self.assertIn("HUD was not enabled", result.stderr)
        self.assertEqual(
            "receive", (self.base / "current-mode").read_text().strip())
        self.assertEqual("1\n", self.read_state("starts"))
        self.assertIn("ENTRYEVO_GUIDANCE_MODE=receive", self.config.read_text())

    def test_resume_needs_no_target_hash_utility(self):
        result = self.run_script(
            "resume-hud.sh",
            env={"FAKE_RESUME_LOG": "1", "ENTRYEVO_SHA256SUM": "/missing/tool"})
        self.assertIn("RESUME preflight=passed", result.stdout)
        self.assertEqual("2\n", self.read_state("starts"))

    def test_resume_ignores_stale_log_success(self):
        log = Path(self.env["ENTRYEVO_GUIDANCE_LOG"])
        log.write_text(
            "runtime ready; configured staged mode\n"
            "identify status=0 ready=1 session=1 old=1 new=2\n"
            "decode id=5202 status=0 type=0 distance_m=0 distance_text= "
            "unit=0 road_bytes=0 output=0 layout=0 drawn=0 most=\n")
        result = self.run_script("resume-hud.sh", expect=4)
        self.assertIn("HUD was not enabled", result.stderr)
        self.assertEqual("1\n", self.read_state("starts"))
        self.assertIn("ENTRYEVO_GUIDANCE_MODE=receive", self.config.read_text())


if __name__ == "__main__":
    unittest.main()
