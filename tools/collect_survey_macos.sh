#!/bin/sh
# macOS/Linux host wrapper. All output files are created on this computer.
set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  printf 'Usage: %s root@HEAD_UNIT_IP [state-name]\n' "$0" >&2
  printf 'Example states: 00-stock, 01-carplay-idle, 02-apple-maps-nav, 03-oem-nav\n' >&2
  exit 2
fi

TARGET=$1
STATE=${2:-00-stock}
case "$STATE" in
  *[!A-Za-z0-9._-]*)
    printf 'State name may contain only letters, digits, dot, underscore and dash.\n' >&2
    exit 2
    ;;
esac

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT_DIR="$SCRIPT_DIR/../surveys"
mkdir -p "$OUT_DIR"
STAMP=$(date '+%Y%m%d-%H%M%S')
OUT="$OUT_DIR/${STAMP}-${STATE}.txt"

printf 'Collecting read-only survey from %s\n' "$TARGET"
printf 'Local output: %s\n' "$OUT"
printf 'The head unit script performs no writes or service changes.\n'

ssh -o ConnectTimeout=10 "$TARGET" 'sh -s' \
  < "$SCRIPT_DIR/entryevo_readonly_survey.sh" > "$OUT"

printf 'Survey saved: %s\n' "$OUT"
printf 'Review or redact private data before sharing it.\n'
