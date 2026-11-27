#!/bin/sh
# EntryNav2 MINI F54 persistent CARPLAY wrapper (via AUFS UpdateLayer1).
# Overlaid onto /opt/app/usr/MediaPlayer/bin/CARPLAY at boot by aufs_mount.sh.
# All binaries live on persistent rw+exec partition /opt/app/cisu (mmcblk0p6).

BASE=/opt/app/cisu/entryevo-guidance
REAL="$BASE/CARPLAY.real"
LIB="$BASE/libentryevo_guidance.so"
FWD="$BASE/entryevo-guidance-forwarder"

# Fallback to stock path if CARPLAY.real is ever missing.
if [ ! -x "$REAL" ]; then
  exec /opt/app/usr/MediaPlayer/bin/CARPLAY "$@"
fi

# Emergency bypass switch: touch /opt/app/cisu/entryevo-guidance/disabled
if [ -f "$BASE/disabled" ]; then
  exec "$REAL" "$@"
fi

# Start independent MOST Packetizer forwarder once (BEFORE exporting LD_PRELOAD).
if [ -x "$FWD" ] && ! pidof entryevo-guidance-forwarder >/dev/null 2>&1; then
  LD_LIBRARY_PATH=/usr/lib:/usr/local/lib "$FWD" >/dev/null 2>&1 &
fi

if [ -r "$LIB" ]; then
  export LD_PRELOAD="$LIB"
  export ENTRYEVO_GUIDANCE_MODE=hud
  export ENTRYEVO_RGD_COMPONENT=0x0f0e
fi

exec "$REAL" "$@"
