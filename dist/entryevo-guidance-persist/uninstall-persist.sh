#!/bin/sh
# Cleanly uninstall persistent EntryNav2 MINI F54 CarPlay HUD guidance and restore stock state.
set -eu

BASE=/opt/app/cisu/entryevo-guidance
LAYER=/opt/app/cisu/HeadUnitInstaller/install/UpdateLayer1
MARKER=/opt/app/cisu/HeadUnitInstaller/install/layer1.filestore
OVL_CARPLAY="$LAYER/MediaPlayer/bin/CARPLAY"

echo "=== Stopping forwarder & cleaning temporary /run drop-ins ==="
systemctl stop entryevo-guidance-forwarder.service >/dev/null 2>&1 || true
FWD_PIDS=$(pidof entryevo-guidance-forwarder 2>/dev/null || true)
if [ -n "$FWD_PIDS" ]; then
  kill $FWD_PIDS 2>/dev/null || true
fi
rm -f /run/systemd/system/CARPLAY.service.d/zz-entryevo-guidance.conf \
      /run/systemd/system/entryevo-guidance-forwarder.service
systemctl daemon-reload >/dev/null 2>&1 || true

echo "=== Removing AUFS UpdateLayer1 wrapper & persistent files ==="
rm -f "$OVL_CARPLAY"
rmdir "$LAYER/MediaPlayer/bin" "$LAYER/MediaPlayer" 2>/dev/null || true
if [ -d "$LAYER" ] && [ -z "$(ls -A "$LAYER" 2>/dev/null)" ]; then
  rm -f "$MARKER"
fi
rm -rf "$BASE"
sync

echo "UNINSTALLED. Reboot head unit to restore 100% stock /opt/app/usr mount."
