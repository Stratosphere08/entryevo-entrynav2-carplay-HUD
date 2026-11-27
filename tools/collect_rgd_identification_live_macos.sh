#!/bin/sh
# Observe existing CarPlay logs for 90 seconds during a user-initiated reconnect.
set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  printf 'Usage: %s root@HEAD_UNIT_IP [state-name]\n' "$0" >&2
  printf 'Default state: 07-rgd-identification-live\n' >&2
  exit 2
fi

TARGET=$1
STATE=${2:-07-rgd-identification-live}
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

printf 'After logging in, disconnect and reconnect CarPlay while the vehicle remains stationary.\n'
printf 'Read-only observation lasts at most 90 seconds and stops early after a match.\n'
printf 'Sanitized local output: %s\n' "$OUT"
printf 'No Start request, service call, injection or target-side write is performed.\n'

set +e
ssh -o ConnectTimeout=10 "$TARGET" 'sh -s - 90' \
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
