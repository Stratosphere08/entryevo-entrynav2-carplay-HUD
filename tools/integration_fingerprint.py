#!/usr/bin/env python3
"""Fingerprint the integration covered by the saved receive-stage baseline."""

import argparse
import hashlib
from pathlib import Path
import sys


ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "dist" / "entryevo-guidance-candidate" / "integration.sha256"
FILES = (
    "src/carplay_preload.cpp",
    "src/hook_call_gate.cpp",
    "src/hook_call_gate.h",
    "src/carplay_hook_bridge.cpp",
    "src/carplay_hook_bridge.h",
    "src/carplay_arm32.cpp",
    "src/carplay_arm32.h",
    "src/guidance_candidate.cpp",
    "src/guidance_candidate.h",
    "src/native_session_manager.cpp",
    "src/native_session_manager.h",
    "src/native_subscription_pump.cpp",
    "src/native_subscription_pump.h",
    "src/joinable_native_worker.cpp",
    "src/joinable_native_worker.h",
    "src/acquisition_session.cpp",
    "src/acquisition_session.h",
    "src/rgd_guidance_adapter.cpp",
    "src/rgd_guidance_adapter.h",
    "src/guidance_model.cpp",
    "src/guidance_model.h",
    "src/guidance_datagram.cpp",
    "src/guidance_datagram.h",
    "src/entryevo_guidance_udp.cpp",
    "src/entryevo_guidance_udp.h",
    "src/entryevo_guidance_forwarder.cpp",
    "src/f54_hud.cpp",
    "src/f54_hud.h",
    "src/identify_rgd_builder.cpp",
    "src/identify_rgd_builder.h",
    "src/nme_array_owner.cpp",
    "src/nme_array_owner.h",
    "src/entryevo_guidance.map",
    "reference/EntryNav2-CarPlay-Cluster/rgd/iap2_rgd.c",
    "reference/EntryNav2-CarPlay-Cluster/rgd/iap2_rgd.h",
    "dist/entryevo-guidance-candidate/deploy.sh",
    "dist/entryevo-guidance-candidate/activate.sh",
    "dist/entryevo-guidance-candidate/rollback.sh",
    "dist/entryevo-guidance-candidate/service-control.sh",
    "dist/entryevo-guidance-candidate/mark-pass.sh",
    "dist/entryevo-guidance-candidate/resume-hud.sh",
    "tools/integration_fingerprint.py",
)


def fingerprint():
    digest = hashlib.sha256()
    for name in FILES:
        digest.update(name.encode("utf-8"))
        digest.update(b"\0")
        digest.update((ROOT / name).read_bytes())
        digest.update(b"\0")
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    actual = fingerprint()
    if args.check:
        try:
            recorded = MANIFEST.read_text().strip()
        except FileNotFoundError:
            recorded = ""
        if recorded != actual:
            print(
                "Integration fingerprint is stale; the saved receive baseline "
                "must not be reused until the affected stages are revalidated.",
                file=sys.stderr,
            )
            return 1
    print(actual)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
