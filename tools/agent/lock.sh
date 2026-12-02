#!/bin/sh
# Run a command while holding a lock that every worktree and session on this Mac shares.
#   tools/agent/lock.sh <lock folder> <command> [args...]
# Used by build_lock.sh (one ESP-IDF build at a time) and app_tests.sh (one run on the iPhone simulators at a time).
# The lock is a folder, taken with mkdir: its pid file names the process that holds it (this script), its owner file
# says which checkout. A lock held by a live process is waited for, with no time limit, checking every
# TILT_LOCK_POLL seconds (30); who holds it is said once, and again only when the holder changes. The lock is stale
# only when that process is gone, never just because a run is long: then it is taken over.
# The command's exit status is this script's. INT or TERM is sent on to the command, and the lock goes only after
# the command has ended (a simulator or build folder still in use stays locked). TILT_LOCK_SAY names the caller in
# its messages.
set -u
SAY=${TILT_LOCK_SAY:-lock}
[ $# -gt 1 ] || { echo "usage: lock.sh <lock folder> <command> [args...]" >&2; exit 2; }
LOCK=$1; shift
SAID=""
until mkdir "$LOCK" 2>/dev/null; do
  HOLDER=$(cat "$LOCK/pid" 2>/dev/null || true)
  # Gone only when it still is a moment later, under the same pid: a holder that just let go and a new one that just
  # took the lock are not mistaken for a dead one.
  if [ -n "$HOLDER" ] && ! kill -0 "$HOLDER" 2>/dev/null && sleep 1 && [ -d "$LOCK" ] &&
     [ "$(cat "$LOCK/pid" 2>/dev/null || true)" = "$HOLDER" ] && ! kill -0 "$HOLDER" 2>/dev/null; then
    echo "$SAY: the holder ($(cat "$LOCK/owner" 2>/dev/null)) is gone; taking the lock." >&2
    mv "$LOCK" "$LOCK.stale.$$" 2>/dev/null && rm -rf "$LOCK.stale.$$"; SAID=""; continue
  fi
  # No owner file yet: the holder is between mkdir and writing it. Said once; its name comes when it is written.
  WHO=$(cat "$LOCK/owner" 2>/dev/null || true)
  if [ -z "$SAID" ] || { [ -n "$WHO" ] && [ "$WHO" != "$SAID" ]; }; then
    echo "$SAY: waiting for ${WHO:-another run}..." >&2; SAID=${WHO:-someone}
  fi
  sleep "${TILT_LOCK_POLL:-30}"
done
# Written aside, then renamed in (one step): a waiting run never reads half a pid ("12" of 12345), finds no such
# process and takes a live lock over. Linux lets a read see a file half written.
echo $$ > "$LOCK/pid.$$" && mv -f "$LOCK/pid.$$" "$LOCK/pid"
echo "$(basename "$(git rev-parse --show-toplevel 2>/dev/null || pwd)") pid $$" > "$LOCK/owner.$$" && mv -f "$LOCK/owner.$$" "$LOCK/owner"
# Remove the lock only while it is still ours.
trap '[ "$(cat "$LOCK/pid" 2>/dev/null)" = $$ ] && rm -rf "$LOCK"' EXIT
# The command runs in the background so a signal reaches this script while it runs; a background command would
# otherwise ignore INT and read /dev/null, so INT is set back to the default and stdin (when open) is passed on.
# The EXIT trap goes too: a subshell that ran it would let go of the lock while the command runs ($$ there is still
# this script's pid).
if [ -e /dev/fd/0 ]; then exec 3<&0; else exec 3</dev/null; fi
( trap - INT QUIT EXIT; exec "$@" 0<&3 3<&- ) &
CHILD=$!
trap 'kill -INT "$CHILD" 2>/dev/null' INT
trap 'kill -TERM "$CHILD" 2>/dev/null' TERM
# wait returns early when a signal comes: wait again until the command has really ended.
while :; do
  wait "$CHILD"; RC=$?
  kill -0 "$CHILD" 2>/dev/null || break
done
# Ended while wait was cut short by a signal: the shell kept its status, and this wait gives it (127 once given).
wait "$CHILD" 2>/dev/null; R=$?; [ "$R" = 127 ] || RC=$R
exit "$RC"
