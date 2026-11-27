#!/bin/sh
# Narrow read-only IdentificationInformation capture. Run through SSH stdin.
# No files are written, no services are called, and no packets are sent.

section() {
  printf '\n\n===== %s =====\n' "$1"
}

run() {
  printf '\n$'
  for arg in "$@"; do
    printf ' %s' "$arg"
  done
  printf '\n'
  "$@" 2>&1 || printf '[command exited with status %s]\n' "$?"
}

section 'RGD identification metadata'
printf 'Only outgoing message ID 1D01 is selected; no full log is dumped.\n'
printf 'No writes, mounts, service connections, injections, or message sends.\n'
run uname -a
if [ -r /etc/version ]; then
  run cat /etc/version
else
  printf '/etc/version is not readable\n'
fi

section 'outgoing IdentificationInformation candidates'
DURATION=${1:-0}
case "$DURATION" in
  *[!0-9]*)
    printf 'Observation duration must be a nonnegative integer.\n'
    exit 2
    ;;
esac
if [ "$DURATION" -gt 120 ]; then
  printf 'Observation duration is limited to 120 seconds.\n'
  exit 2
fi
printf 'Observation duration: %s seconds.\n' "$DURATION"
found_carplay_log=0
found_identification=0

select_identification() {
  for path in /tmp/Mediaplayer/*_CARP_*.txt; do
    [ -f "$path" ] || continue
    found_carplay_log=1
    if [ -r "$path" ]; then
      matches=$(grep -aE -m 100 'ThreadSendPacket.*\[40,40,[0-9A-Fa-f][0-9A-Fa-f],[0-9A-Fa-f][0-9A-Fa-f],1D,01,' "$path" 2>/dev/null |
        while IFS= read -r line; do
          printf '%s\n' "$line"
        done)
      if [ -n "$matches" ]; then
        found_identification=1
        printf '%s\n' "$matches"
      fi
    fi
  done
}

select_identification
elapsed=0
while [ "$found_identification" -eq 0 ] && [ "$elapsed" -lt "$DURATION" ]; do
  sleep 1
  select_identification
  elapsed=$((elapsed + 1))
done

if [ "$found_carplay_log" -eq 0 ]; then
  printf 'No existing CarPlay text log was found.\n'
elif [ "$found_identification" -eq 0 ]; then
  printf 'NO_IDENTIFICATION_INFORMATION_CANDIDATES\n'
fi

section 'end'
printf 'Read-only RGD identification survey complete.\n'
