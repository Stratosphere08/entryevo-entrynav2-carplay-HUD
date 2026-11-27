#!/bin/sh
# Read-only OEM-navigation process survey. Run on EntryEvo through SSH stdin.
# No files, mounts, configuration, vehicle services or processes are changed.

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

section 'survey metadata'
printf 'Purpose: read-only EntryEvo OEM navigation process survey\n'
printf 'No writes, mounts, service connections, restarts, or configuration changes.\n'
run date
run id
run uname -a
if [ -r /etc/version ]; then
  run cat /etc/version
fi

section 'process list'
run ps

section 'OEM navigation processes'
found=0
for proc in /proc/[0-9]*; do
  [ -r "$proc/cmdline" ] || continue
  cmd=$(tr '\000' ' ' < "$proc/cmdline" 2>/dev/null)
  [ -n "$cmd" ] || continue
  printf '%s\n' "$cmd" | grep -Eiq 'apnnavc|navistarter|navstartup' || continue
  found=1
  pid=${proc#/proc/}
  printf '\n--- PID %s ---\ncmdline: %s\n' "$pid" "$cmd"
  run readlink "$proc/exe"
  if [ -r "$proc/status" ]; then
    run cat "$proc/status"
  fi
  if [ -r "$proc/maps" ]; then
    printf '\nLoaded executable and library paths:\n'
    grep -E '/opt/|/usr/|\.so' "$proc/maps" 2>/dev/null || true
  fi
  if [ -d "$proc/fd" ]; then
    run ls -l "$proc/fd"
  fi
done
if [ "$found" -eq 0 ]; then
  printf 'No apnnavc, navistarter or NavStartup process found.\n'
fi

section 'end'
printf 'Read-only OEM survey complete.\n'
