#!/usr/bin/env python3
"""Static guardrails for scripts that run on the head unit."""

from pathlib import Path
import re

ROOT = Path(__file__).parents[1]
SCRIPTS = sorted((ROOT / "tools").glob("entryevo_*_survey.sh"))

FORBIDDEN = {
    "filesystem remount": r"\bmount\s+[^\n]*(?:-o|remount|bind)",
    "file deletion": r"(^|[;&|]\s*)rm\s",
    "file move/copy": r"(^|[;&|]\s*)(mv|cp)\s",
    "permission changes": r"(^|[;&|]\s*)(chmod|chown)\s",
    "process control": r"(^|[;&|]\s*)(kill|killall|reboot|shutdown|systemctl|service)\s",
    "SSH or SCP from target": r"(^|[;&|]\s*)(ssh|scp)\s",
}

if not SCRIPTS:
    raise SystemExit("No target survey scripts found")

for script_path in SCRIPTS:
    script = script_path.read_text(encoding="utf-8")
    failures = []
    # The only output redirections permitted on the target discard output or
    # merge stderr into stdout. Any other '>' is a possible target-side write.
    redirect_scan = script.replace("2>/dev/null", "").replace("2>&1", "").replace(">/dev/null", "")
    if ">" in redirect_scan:
        failures.append("write/redirection on target")
    for name, pattern in FORBIDDEN.items():
        if re.search(pattern, script, re.MULTILINE):
            failures.append(name)

    for marker in ["cat /etc/version", "uname -a", "survey complete"]:
        if marker not in script:
            failures.append(f"missing expected marker: {marker}")

    if failures:
        raise SystemExit(f"{script_path.name} guardrail failed: " + ", ".join(failures))
    print(f"{script_path.name}: static guardrails passed")
