#!/bin/sh
# macOS/Linux host wrapper for the second, read-only EntryEvo collection.
# The survey and all copied files stay on this computer.
set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  printf 'Usage: %s root@HEAD_UNIT_IP [state-name]\n' "$0" >&2
  printf 'Run while OEM route guidance is visible on the cluster/HUD.\n' >&2
  exit 2
fi

TARGET=$1
STATE=${2:-03-oem-nav-detail}
case "$STATE" in
  *[!A-Za-z0-9._-]*)
    printf 'State name may contain only letters, digits, dot, underscore and dash.\n' >&2
    exit 2
    ;;
esac

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
STAMP=$(date '+%Y%m%d-%H%M%S')
OUT_DIR="$SCRIPT_DIR/../analysis/${STAMP}-${STATE}"
mkdir -p "$OUT_DIR"
CONTROL_DIR=$(mktemp -d "${TMPDIR:-/tmp}/entryevo-analysis.XXXXXX")
SOCKET="$CONTROL_DIR/ssh"
TARGET_FOR_CLEANUP=$TARGET
cleanup() {
  ssh -S "$SOCKET" -O exit "$TARGET_FOR_CLEANUP" >/dev/null 2>&1 || true
  rm -rf "$CONTROL_DIR"
}
trap cleanup EXIT HUP INT TERM

printf 'Opening one reusable SSH connection; enter the password when prompted.\n'
ssh -M -S "$SOCKET" -o ControlPersist=60 -o ConnectTimeout=10 -N -f "$TARGET"

printf 'Collecting the OEM navigation process survey.\n'
ssh -S "$SOCKET" "$TARGET" 'sh -s' \
  < "$SCRIPT_DIR/entryevo_oem_nav_survey.sh" > "$OUT_DIR/oem-nav-processes.txt"
if ! grep -q 'Read-only OEM survey complete.' "$OUT_DIR/oem-nav-processes.txt"; then
  printf 'The process survey is incomplete; stopping before binary copies.\n' >&2
  exit 1
fi

copy_file() {
  remote=$1
  name=$2
  printf 'Reading %s\n' "$remote"
  scp -O -q -o ControlPath="$SOCKET" "$TARGET:$remote" "$OUT_DIR/$name"
  if [ ! -s "$OUT_DIR/$name" ]; then
    printf 'Copied file is missing or empty: %s\n' "$name" >&2
    exit 1
  fi
}

copy_file /opt/app/usr/MediaPlayer/bin/CARPLAY CARPLAY
copy_file /opt/app/usr/MediaPlayer/lib/cinemo/cinemo/libNmeCarPlay.so libNmeCarPlay.so
copy_file /opt/app/usr/MediaPlayer/lib/cinemo/cinemo/libNmeVfs.so libNmeVfs.so
copy_file /opt/navi/EBNavi/libVMostAdapter.so libVMostAdapter.so

if command -v shasum >/dev/null 2>&1; then
  (cd "$OUT_DIR" && shasum -a 256 CARPLAY libNmeCarPlay.so libNmeVfs.so libVMostAdapter.so > SHA256SUMS)
elif command -v sha256sum >/dev/null 2>&1; then
  (cd "$OUT_DIR" && sha256sum CARPLAY libNmeCarPlay.so libNmeVfs.so libVMostAdapter.so > SHA256SUMS)
else
  printf 'No SHA-256 utility found; files were copied but not hashed.\n' >&2
  exit 1
fi

printf 'Analysis files saved: %s\n' "$OUT_DIR"
printf 'Keep this directory private; do not publish the factory binaries.\n'
