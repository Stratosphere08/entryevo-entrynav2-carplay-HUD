#!/bin/sh
# macOS/Linux host wrapper. The target script is read-only; output is local.
set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  printf 'Usage: %s root@HEAD_UNIT_IP [state-name]\n' "$0" >&2
  printf 'Default state: 04-rgd-preflight\n' >&2
  exit 2
fi

TARGET=$1
STATE=${2:-04-rgd-preflight}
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

printf 'Collecting the narrow read-only RGD preflight survey from %s\n' "$TARGET"
printf 'Local output: %s\n' "$OUT"
printf 'No Start request, service call, injection or target-side write is performed.\n'

ssh -o ConnectTimeout=10 "$TARGET" 'sh -s' \
  < "$SCRIPT_DIR/entryevo_rgd_preflight_survey.sh" > "$OUT"

if ! grep -q 'Read-only RGD preflight survey complete.' "$OUT"; then
  printf 'The preflight survey is incomplete; inspect the local output before proceeding.\n' >&2
  exit 1
fi

printf 'Survey saved: %s\n' "$OUT"
printf 'Runtime Group 30 remains unverified unless separate runtime evidence is supplied.\n'
printf 'Review or redact private data before sharing it.\n'
