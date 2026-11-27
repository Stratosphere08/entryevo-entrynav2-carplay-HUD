#!/bin/sh
# macOS/Linux host wrapper. Only the sanitized parser result is saved locally.
set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  printf 'Usage: %s root@HEAD_UNIT_IP [state-name]\n' "$0" >&2
  printf 'Default state: 06-rgd-identification\n' >&2
  exit 2
fi

TARGET=$1
STATE=${2:-06-rgd-identification}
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

printf 'Collecting only outgoing IdentificationInformation candidates from the head unit.\n'
printf 'Sanitized local output: %s\n' "$OUT"
printf 'No Start request, service call, injection or target-side write is performed.\n'

set +e
ssh -o ConnectTimeout=10 "$TARGET" 'sh -s' \
  < "$SCRIPT_DIR/entryevo_rgd_identification_survey.sh" |
  python3 "$SCRIPT_DIR/rgd_log_identification.py" --require-complete > "$OUT"
STATUS=$?
set -e

case "$STATUS" in
  0|3|4)
    printf 'Analysis saved: %s\n' "$OUT"
    printf 'Only sanitized declarations and capture status were saved; raw packets were not retained.\n'
    ;;
  *)
    printf 'Capture or parsing failed; inspect the sanitized local output before proceeding.\n' >&2
    printf 'Sanitized diagnostic output: %s\n' "$OUT" >&2
    exit "$STATUS"
    ;;
esac
