#!/bin/sh
# Check persistent installation and runtime status on EntryNav2 MINI F54.

BASE=/opt/app/cisu/entryevo-guidance
LAYER=/opt/app/cisu/HeadUnitInstaller/install/UpdateLayer1
MARKER=/opt/app/cisu/HeadUnitInstaller/install/layer1.filestore

echo "=== Persistent files ($BASE) ==="
ls -la "$BASE" 2>&1 || true

echo "=== AUFS UpdateLayer1 ==="
ls -la "$LAYER/MediaPlayer/bin/CARPLAY" "$MARKER" 2>&1 || true
mount | grep -i aufs | grep -i /opt/app/usr || echo "(AUFS not mounted yet — activates on next reboot)"

echo "=== Processes ==="
CP_PID=$(pidof CARPLAY 2>/dev/null || true)
FW_PID=$(pidof entryevo-guidance-forwarder 2>/dev/null || true)
echo "CARPLAY pid=${CP_PID:-none}"
echo "forwarder pid=${FW_PID:-none}"
if [ -n "$CP_PID" ]; then
  echo "libentryevo_guidance mapped=$(grep -c libentryevo_guidance /proc/$CP_PID/maps 2>/dev/null || echo 0)"
fi

echo "=== Forwarder log (last 20) ==="
tail -n 20 /tmp/entryevo-guidance-forwarder.log 2>/dev/null || echo "(no log yet)"

echo "=== CARPLAY preload log (last 15) ==="
tail -n 15 /tmp/entryevo-guidance.log 2>/dev/null || echo "(no log yet)"
