#!/bin/sh
# Install EntryNav2 MINI F54 CarPlay HUD + lane guidance persistently on /opt/app/cisu.
# Does NOT modify read-only rootfs or systemd unit files; uses stock aufs_mount.sh UpdateLayer1.
set -eu

SRC_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
BASE=/opt/app/cisu/entryevo-guidance
STOCK_CARPLAY=/opt/app/usr/MediaPlayer/bin/CARPLAY
LAYER=/opt/app/cisu/HeadUnitInstaller/install/UpdateLayer1
MARKER=/opt/app/cisu/HeadUnitInstaller/install/layer1.filestore
OVL_CARPLAY="$LAYER/MediaPlayer/bin/CARPLAY"

echo "=== [1/4] Pre-flight checks ==="
if [ ! -d /opt/app/cisu ] || [ ! -w /opt/app/cisu ]; then
  echo "ERROR: /opt/app/cisu is missing or not writable." >&2
  exit 1
fi
if [ ! -x /usr/local/bin/aufs_mount.sh ]; then
  echo "WARNING: /usr/local/bin/aufs_mount.sh not found; checking boot script..." >&2
fi
for f in libentryevo_guidance.so entryevo-guidance-forwarder carplay-wrapper.sh; do
  if [ ! -f "$SRC_DIR/$f" ]; then
    echo "ERROR: missing $SRC_DIR/$f" >&2
    exit 1
  fi
done

is_elf() {
  [ -x "$1" ] && dd if="$1" bs=4 count=1 2>/dev/null | grep -q 'ELF'
}

echo "=== [2/4] Backing up stock CARPLAY ELF binary ==="
mkdir -p "$BASE" "$LAYER/MediaPlayer/bin"
if is_elf "$BASE/CARPLAY.real"; then
  echo "Keeping existing verified ELF backup: $BASE/CARPLAY.real"
else
  if ! is_elf "$STOCK_CARPLAY"; then
    echo "ERROR: $STOCK_CARPLAY is not an ELF binary (already wrapped or missing)." >&2
    exit 1
  fi
  cp -f "$STOCK_CARPLAY" "$BASE/CARPLAY.real"
  chmod 755 "$BASE/CARPLAY.real"
  echo "Backed up stock ELF -> $BASE/CARPLAY.real"
fi

echo "=== [3/4] Installing binaries & AUFS UpdateLayer1 wrapper ==="
cp -f "$SRC_DIR/libentryevo_guidance.so" "$BASE/libentryevo_guidance.so"
cp -f "$SRC_DIR/entryevo-guidance-forwarder" "$BASE/entryevo-guidance-forwarder"
cp -f "$SRC_DIR/carplay-wrapper.sh" "$BASE/carplay-wrapper.sh"
if [ -f "$SRC_DIR/f54-most-probe" ]; then
  cp -f "$SRC_DIR/f54-most-probe" "$BASE/f54-most-probe"
  chmod 755 "$BASE/f54-most-probe"
fi
if [ -f "$SRC_DIR/uninstall-persist.sh" ]; then
  cp -f "$SRC_DIR/uninstall-persist.sh" "$BASE/uninstall-persist.sh"
  chmod 755 "$BASE/uninstall-persist.sh"
fi
if [ -f "$SRC_DIR/status-persist.sh" ]; then
  cp -f "$SRC_DIR/status-persist.sh" "$BASE/status-persist.sh"
  chmod 755 "$BASE/status-persist.sh"
fi
chmod 755 "$BASE" "$BASE/libentryevo_guidance.so" "$BASE/entryevo-guidance-forwarder" "$BASE/carplay-wrapper.sh"

cp -f "$SRC_DIR/carplay-wrapper.sh" "$OVL_CARPLAY"
chmod 755 "$OVL_CARPLAY"
rm -f "$BASE/disabled"

echo "=== [4/4] Writing AUFS layer1.filestore marker & syncing ==="
: > "$MARKER"
sync

echo ""
echo "INSTALLED persistently to $BASE"
echo "Overlay wrapper : $OVL_CARPLAY"
echo "Overlay marker  : $MARKER"
echo "Next step: reboot the head unit (or let it sleep & wake) to activate automatically."
echo "Rollback anytime: sh $BASE/uninstall-persist.sh"
