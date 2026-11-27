#!/bin/sh
# Narrow read-only RGD preflight survey. Run through SSH stdin.
# No files are written, no services are called, and no process is modified.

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

section 'RGD preflight metadata'
printf 'Purpose: read-only evidence collection for EntryEvo RouteGuidanceDisplayComponent.\n'
printf 'No writes, mounts, service connections, injections, or configuration changes.\n'
run date
run id
run uname -a
if [ -r /etc/version ]; then
  run cat /etc/version
else
  printf '/etc/version is not readable\n'
fi

section 'CarPlay process identity and open file names'
found_carplay=0
for proc in /proc/[0-9]*; do
  [ -r "$proc/cmdline" ] || continue
  cmd=$(tr '\000' ' ' < "$proc/cmdline" 2>/dev/null)
  printf '%s\n' "$cmd" | grep -Eq '(^|/)CARPLAY( |$)' || continue
  found_carplay=1
  pid=${proc#/proc/}
  printf '\n--- CARPLAY PID %s ---\ncmdline: %s\n' "$pid" "$cmd"
  run readlink "$proc/exe"
  if [ -r "$proc/status" ]; then
    run cat "$proc/status"
  fi
  if [ -d "$proc/fd" ]; then
    run ls -l "$proc/fd"
  fi
done
if [ "$found_carplay" -eq 0 ]; then
  printf 'No running CARPLAY process was identified from /proc cmdline.\n'
fi

section 'candidate metadata and configuration file names'
for root in /opt/app/usr/MediaPlayer /usr/local /etc /opt/app/cisu; do
  [ -d "$root" ] || continue
  printf '\nSearching beneath %s\n' "$root"
  find "$root" -maxdepth 6 -type f \( \
    -name '*.xml' -o -name '*.conf' -o -name '*.cfg' -o \
    -name '*.json' -o -name '*.ini' -o -name '*.meta' -o \
    -name '*.pool' -o -name '*.txt' \) -print 2>/dev/null
done

section 'RGD strings in candidate configuration files'
printf 'Matches are static-file evidence only, not proof of an active runtime declaration.\n'
if command -v strings >/dev/null 2>&1; then
  for root in /opt/app/usr/MediaPlayer /usr/local /etc /opt/app/cisu; do
    [ -d "$root" ] || continue
    find "$root" -maxdepth 6 -type f \( \
      -name '*.xml' -o -name '*.conf' -o -name '*.cfg' -o \
      -name '*.json' -o -name '*.ini' -o -name '*.meta' -o \
      -name '*.pool' -o -name '*.txt' \) -print 2>/dev/null |
      while IFS= read -r file; do
        [ -r "$file" ] || continue
        matches=$(strings "$file" 2>/dev/null |
          grep -Eim 40 'IAP_RGD_|RouteGuidanceDisplayComponent|Identify_RouteGuidance')
        if [ -n "$matches" ]; then
          printf '\n--- %s ---\n%s\n' "$file" "$matches"
        fi
      done
  done
else
  printf 'strings is unavailable; skipped\n'
fi

section 'CarPlay text log RGD and identification evidence'
printf 'Only narrowly matched lines are collected; the full log is not dumped.\n'
found_carplay_log=0
for proc in /proc/[0-9]*; do
  [ -r "$proc/cmdline" ] || continue
  cmd=$(tr '\000' ' ' < "$proc/cmdline" 2>/dev/null)
  printf '%s\n' "$cmd" | grep -Eq '(^|/)CARPLAY( |$)' || continue
  for fd in "$proc"/fd/*; do
    [ -e "$fd" ] || continue
    path=$(readlink "$fd" 2>/dev/null)
    case "$path" in
      /tmp/Mediaplayer/*_CARP_*.txt)
        found_carplay_log=1
        printf '\n--- %s ---\n' "$path"
        if [ -r "$path" ]; then
          run ls -l "$path"
          run wc -c "$path"
          matches=$(grep -aEi -m 300 'IAP_RGD_|RouteGuidance|Identify_RouteGuidance|OnStartIdentification|IdentificationInformation|OnIdentificationRejected|StartRouteGuidance|0x5200|DumpMetapool|Group.?30' "$path" 2>/dev/null)
          if [ -n "$matches" ]; then
            printf '%s\n' "$matches"
          else
            printf 'No narrowly matched RGD or identification lines were found.\n'
          fi
        else
          printf 'Log file is not readable.\n'
        fi
        ;;
    esac
  done
done
if [ "$found_carplay_log" -eq 0 ]; then
  printf 'No CarPlay text log was found through /proc file descriptors.\n'
fi

section 'existing metadata-related executables listed but not executed'
for root in /opt/app/usr/MediaPlayer/bin /usr/local/bin /usr/bin /opt/bin; do
  [ -d "$root" ] || continue
  printf '\nSearching beneath %s\n' "$root"
  find "$root" -maxdepth 3 -type f \( \
    -name '*meta*' -o -name '*pool*' -o -name '*cinemo*' -o \
    -name '*iap*' -o -name '*CARPLAY*' \) -print 2>/dev/null
done

section 'runtime evidence boundary'
printf 'RGD runtime declaration status: UNVERIFIED by this read-only survey.\n'
printf 'A runtime Group 30 declaration requires an actual metapool dump or a captured IdentificationInformation message.\n'
printf 'Absence of matching strings in these files is not proof of runtime absence.\n'
printf 'Read-only RGD preflight survey complete.\n'
