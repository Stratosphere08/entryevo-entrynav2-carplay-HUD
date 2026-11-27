#!/bin/sh
# Narrow read-only scan of existing CarPlay metapool dumps. Run through SSH stdin.
# No waiting, reconnect, target-side write, service call, or packet send.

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

section 'RGD metapool existing-log metadata'
printf 'Only existing CarPlay logs are scanned; no live wait or reconnect is requested.\n'
printf 'Only dump headers and IAP_RGD entries are selected; no full log is dumped.\n'
printf 'No writes, mounts, service connections, injections, configuration changes, or message sends.\n'
run uname -a
if [ -r /etc/version ]; then
  run cat /etc/version
else
  printf '/etc/version is not readable\n'
fi

section 'existing metapool dump candidates'
printf 'Maximum selected lines per file: 500.\n'
found_carplay_log=0
file_ordinal=0
for path in /tmp/Mediaplayer/*_CARP_*.txt; do
  [ -f "$path" ] || continue
  found_carplay_log=1
  [ -r "$path" ] || continue
  file_ordinal=$((file_ordinal + 1))
  printf 'METAPOOL_LOG_FILE_BEGIN ordinal=%s\n' "$file_ordinal"
  grep -aE 'ItemCount: [0-9]+|MemoryUsage: [0-9]+ bytes|title [0-9]{1,5} index [0-9]{1,5} IAP_RGD_[A-Z0-9_]+:' "$path" 2>/dev/null |
    awk -v maximum=500 '
      NR <= maximum { print; next }
      { limited=1 }
      END { if (limited) print "METAPOOL_MATCH_LIMIT_REACHED" }
    '
  printf 'METAPOOL_LOG_FILE_END ordinal=%s\n' "$file_ordinal"
done

if [ "$found_carplay_log" -eq 0 ]; then
  printf 'No existing CarPlay text log was found.\n'
fi
printf 'Absence of a dump is UNVERIFIED, not evidence that RGD is unsupported.\n'

section 'end'
printf 'Read-only RGD metapool log survey complete.\n'
