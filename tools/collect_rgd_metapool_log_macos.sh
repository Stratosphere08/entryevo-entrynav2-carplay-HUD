#!/bin/sh
# macOS/Linux host wrapper. Only the sanitized parser result is saved locally.
set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  printf 'Usage: %s root@HEAD_UNIT_IP [state-name]\n' "$0" >&2
  printf 'Default state: 08-rgd-metapool-existing-logs\n' >&2
  exit 2
fi

TARGET=$1
STATE=${2:-08-rgd-metapool-existing-logs}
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

printf 'Scanning only existing CarPlay logs for native metapool dump entries.\n'
printf 'There is no wait, reconnect request, runtime query, or log-level change.\n'
printf 'Sanitized local output: %s\n' "$OUT"
printf 'No Start request, service call, injection or target-side write is performed.\n'

set +e
ssh -o ConnectTimeout=10 "$TARGET" 'sh -s' \
  < "$SCRIPT_DIR/entryevo_rgd_metapool_log_survey.sh" |
  python3 "$SCRIPT_DIR/rgd_log_metapool.py" --require-complete > "$OUT"
STATUS=$?
set -e

case "$STATUS" in
  0|4)
    printf 'Analysis saved: %s\n' "$OUT"
    printf 'Only sanitized declaration fields and capture status were saved; raw log lines were not retained.\n'
    ;;
  *)
    printf 'Capture or parsing failed; inspect the sanitized local output before proceeding.\n' >&2
    printf 'Sanitized diagnostic output: %s\n' "$OUT" >&2
    exit "$STATUS"
    ;;
esac
