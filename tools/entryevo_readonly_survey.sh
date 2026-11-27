#!/bin/sh
# Read-only EntryEvo survey. Run on the head unit through SSH stdin.
# The script does not write files, remount filesystems, change configuration,
# connect to vehicle services, or stop/restart any process.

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
printf 'Purpose: read-only EntryEvo CarPlay and navigation survey\n'
printf 'No writes, mounts, service connections, restarts, or configuration changes.\n'
run date
run id
run pwd
run uname -a
if [ -r /etc/version ]; then
  run cat /etc/version
else
  printf '/etc/version is not readable\n'
fi

section 'CPU and memory'
if [ -r /proc/cpuinfo ]; then
  run cat /proc/cpuinfo
fi
if [ -r /proc/meminfo ]; then
  run cat /proc/meminfo
fi

section 'filesystems and mount state'
run df -k
run mount

section 'process list'
run ps

section 'CarPlay, iAP2, HMI, navigation and MOST processes'
for proc in /proc/[0-9]*; do
  [ -r "$proc/cmdline" ] || continue
  cmd=$(tr '\000' ' ' < "$proc/cmdline" 2>/dev/null)
  [ -n "$cmd" ] || continue
  printf '%s\n' "$cmd" | grep -Eiq 'carplay|iapo?d|iap2|connectivity|alps|hmi|vmost|navigation|apnnavc|navistarter|navstartup|rueko|remoteinstrument' || continue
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

section 'candidate binaries, libraries and configuration paths'
for root in /opt /usr/lib; do
  [ -d "$root" ] || continue
  printf '\nSearching beneath %s\n' "$root"
  find "$root" -maxdepth 6 -print 2>/dev/null | grep -Ei 'carplay|iap2?|ipod|vmost|rueko|remoteinstrument|navstartup|hmi.*plugin' || true
done

section 'route-guidance strings in narrowly selected files'
if command -v strings >/dev/null 2>&1; then
  for root in /opt /usr/lib; do
    [ -d "$root" ] || continue
    find "$root" -maxdepth 6 -type f -print 2>/dev/null |
      grep -Ei 'carplay|iap2?|ipod|vmost|rueko|remoteinstrument' |
      while IFS= read -r file; do
        [ -f "$file" ] || continue
        matches=$(strings "$file" 2>/dev/null | grep -Eim 40 'RouteGuidance|StartRouteGuidance|RICServiceGuidance|RueKoIC|HUD.?Terminal|iAP2')
        if [ -n "$matches" ]; then
          printf '\n--- %s ---\n%s\n' "$file" "$matches"
        fi
      done
  done
else
  printf 'strings is unavailable; skipped\n'
fi

section 'local sockets and network state without connecting'
if [ -r /proc/net/unix ]; then
  run cat /proc/net/unix
fi
if [ -r /proc/net/arp ]; then
  run cat /proc/net/arp
fi
if [ -r /proc/net/route ]; then
  run cat /proc/net/route
fi
if command -v netstat >/dev/null 2>&1; then
  # EntryEvo's BusyBox netstat has no -p option; socket ownership is read from /proc.
  run netstat -ln
fi

section 'D-Bus and runtime socket paths'
for path in /tmp/session_bus_socket /run/system /run/system/0 /var/run/dbus; do
  if [ -e "$path" ]; then
    run ls -ld "$path"
  fi
done

section 'end'
printf 'Read-only survey complete.\n'
