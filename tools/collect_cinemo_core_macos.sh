#!/bin/sh
# macOS/Linux host wrapper for read-only Cinemo core library collection.
# The copied files stay on this computer; nothing is written to the head unit.
set -eu

if [ "$#" -ne 1 ]; then
  printf 'Usage: %s root@HEAD_UNIT_IP\n' "$0" >&2
  printf 'Run with the head unit reachable over ENET; no navigation state is required.\n' >&2
  exit 2
fi

TARGET=$1
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
STAMP=$(date '+%Y%m%d-%H%M%S')
OUT_DIR="$SCRIPT_DIR/../analysis/${STAMP}-04-cinemo-core"
mkdir -p "$OUT_DIR"
CONTROL_DIR=$(mktemp -d "${TMPDIR:-/tmp}/entryevo-cinemo-core.XXXXXX")
SOCKET="$CONTROL_DIR/ssh"
cleanup() {
  ssh -S "$SOCKET" -O exit "$TARGET" >/dev/null 2>&1 || true
  rm -rf "$CONTROL_DIR"
}
trap cleanup EXIT HUP INT TERM

printf 'Opening one reusable SSH connection; enter the password when prompted.\n'
ssh -M -S "$SOCKET" -o ControlPersist=60 -o ConnectTimeout=10 -N -f "$TARGET"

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

CINEMO_DIR=/opt/app/usr/MediaPlayer/lib/cinemo
copy_file "$CINEMO_DIR/libNme.so" libNme.so
copy_file "$CINEMO_DIR/libNmeBaseClasses.so" libNmeBaseClasses.so
copy_file "$CINEMO_DIR/libNmeSDK.so" libNmeSDK.so

if command -v shasum >/dev/null 2>&1; then
  (cd "$OUT_DIR" && shasum -a 256 libNme.so libNmeBaseClasses.so libNmeSDK.so > SHA256SUMS)
elif command -v sha256sum >/dev/null 2>&1; then
  (cd "$OUT_DIR" && sha256sum libNme.so libNmeBaseClasses.so libNmeSDK.so > SHA256SUMS)
else
  printf 'No SHA-256 utility found; files were copied but not hashed.\n' >&2
  exit 1
fi

printf 'Cinemo core files saved: %s\n' "$OUT_DIR"
printf 'Keep this directory private; do not publish the factory binaries.\n'
