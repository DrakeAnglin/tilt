#!/bin/sh
# Run a command while holding a lock that every worktree and session on this Mac shares.
#   tools/agent/lock.sh [--wait <seconds>] <lock folder> <command> [args...]
# Every lock in tools/agent/ goes through here, so there is one copy of the rule: build_lock.sh (one ESP-IDF build at
# a time), app_tests.sh (one run on the iPhone simulators at a time), clean_worktrees.sh (one cleaner, and its trim of
# build folders under the build lock) and merge_pr.sh (one merge at a time).
# The lock is a folder, made with one mkdir system call (os.mkdir in python3, not the mkdir command: on CI the command
# once told two runs that made the same folder at the same moment that each had made it): its pid file names the
# process that holds it (this script), its owner file says which checkout. A lock held by a live process is waited
# for, checking every TILT_LOCK_POLL seconds (30); who holds it is said once, and again only when the holder changes.
# No --wait: no time limit. --wait <seconds>: when the holder is still live after that long (0: at once), it says who
# holds the lock, runs nothing and exits 75 (busy).
# The lock is stale only when its process is gone, never just because a run is long: then it is taken over, in every
# mode. Gone means gone twice, a second apart, under the same pid. A lock with no pid for over a minute (its holder
# was killed between making it and writing the pid) is taken over too; younger, it is a holder still starting.
# Taking over is one run at a time: the step runs under an exclusive flock on <lock>.takeover (the system lets go of
# it when its process ends, so it is never left behind), and under it the lock is looked at again: only when it still
# holds the pid judged gone (or still no pid) and that process is still gone is it moved away. Otherwise back to the
# loop. Letting go runs under the same guard: only a lock that still holds this run's pid is moved away. The guard
# file stays, empty: removing it would let two runs take over at once again.
# A lock that cannot be made (no folder there, and making it fails twice: a missing parent folder, a file in the way)
# or whose pid cannot be written: it says why, runs nothing and exits 74.
# The command's exit status is this script's. INT or TERM is sent on to the command, and the lock goes only after
# the command has ended (a simulator or build folder still in use stays locked). TILT_LOCK_SAY names the caller in
# its messages. TILT_LOCK_PAUSE (seconds, for the tests) is slept between judging the holder gone and taking over.
set -u
SAY=${TILT_LOCK_SAY:-lock}
usage() { echo "usage: lock.sh [--wait <seconds>] <lock folder> <command> [args...]" >&2; exit 2; }
WAIT=""
if [ "${1:-}" = --wait ]; then
  case "${2:-}" in ''|*[!0-9]*) usage ;; esac
  WAIT=$2; shift 2
fi
[ $# -gt 1 ] || usage
LOCK=$1; shift
SAID=""
WAITED=0

# The steps that change a lock folder, run with python3 -c:
#   make <lock> <say>     make it: exit 0 made, 1 a folder is there (held), 74 it cannot be made (says why). No folder
#                         there after a failure: once more first (a holder may just have let go).
#   take <lock> <pid>     take over, when the lock still holds the pid judged gone ("": still no pid, over a minute
#                         old) and that process is still gone
#   release <lock> <pid>  let go, when the lock still holds this pid (ours)
# take and release run under the guard, so no two of them ever run at once: exit 0 when the folder was moved away
# (then removed), 1 when the step no longer applies (another run got there first, the holder is back), 74 when it
# failed (the guard or the move hit an error: says why).
LOCKPY='
import fcntl, os, shutil, sys, time
mode, lock, arg, say = sys.argv[1:5]
if mode == "make":
    for _ in (1, 2):
        try:
            os.mkdir(lock)
            sys.exit(0)
        except OSError as e:
            if os.path.isdir(lock):
                sys.exit(1)
            err = e
    sys.stderr.write("%s: cannot make the lock %s: %s\n" % (say, lock, err.strerror))
    sys.exit(74)
def gone(pid):
    try:
        os.kill(int(pid), 0)
    except (ValueError, OverflowError, ProcessLookupError):
        return True
    except PermissionError:
        return False
    return False
step = "take the lock over" if mode == "take" else "let go of the lock"
try:
    with open(lock + ".takeover", "a") as guard:
        fcntl.flock(guard, fcntl.LOCK_EX)
        try:
            with open(os.path.join(lock, "pid")) as f:
                pid = f.read().strip()
        except (FileNotFoundError, NotADirectoryError):
            pid = ""
        if not os.path.isdir(lock) or pid != arg:
            sys.exit(1)
        if mode == "take" and pid and not gone(pid):
            sys.exit(1)
        if mode == "take" and not pid and time.time() - os.stat(lock).st_mtime <= 60:
            sys.exit(1)
        stale = "%s.stale.%d" % (lock, os.getpid())
        os.rename(lock, stale)
except Exception as e:
    sys.stderr.write("%s: cannot %s %s: %s\n" % (say, step, lock, getattr(e, "strerror", None) or e))
    sys.exit(74)
shutil.rmtree(stale, ignore_errors=True)
'
# Exit 0 taken over, 1 no longer applies (back to the loop); anything else: it failed and said why, so stop (74).
take_over() {
  python3 -c "$LOCKPY" take "$LOCK" "$1" "$SAY"; TRC=$?
  [ "$TRC" -le 1 ] || exit 74
  return "$TRC"
}

while :; do
  python3 -c "$LOCKPY" make "$LOCK" - "$SAY"; RC=$?
  [ "$RC" = 0 ] && break
  [ "$RC" = 74 ] && exit 74
  [ "$RC" = 1 ] || { echo "$SAY: could not make the lock (python3 exit $RC)." >&2; exit 74; }
  HOLDER=$(cat "$LOCK/pid" 2>/dev/null || true)
  WHO=$(cat "$LOCK/owner" 2>/dev/null || true)
  # Gone only when it still is a moment later, under the same pid: a holder that just let go and a new one that just
  # took the lock are not mistaken for a dead one.
  if [ -n "$HOLDER" ] && ! kill -0 "$HOLDER" 2>/dev/null && sleep 1 && [ -d "$LOCK" ] &&
     [ "$(cat "$LOCK/pid" 2>/dev/null || true)" = "$HOLDER" ] && ! kill -0 "$HOLDER" 2>/dev/null; then
    sleep "${TILT_LOCK_PAUSE:-0}"
    if take_over "$HOLDER"; then echo "$SAY: the holder (${WHO:-pid $HOLDER}) is gone; took the lock over." >&2; fi
    SAID=""; continue
  fi
  if [ -z "$HOLDER" ] && [ -d "$LOCK" ] && take_over ""; then
    echo "$SAY: the lock had no pid for over a minute (its holder never started); took it over." >&2
    SAID=""; continue
  fi
  # A live holder (or one still starting): wait, up to the limit. The seconds slept are counted, not read off the
  # clock: whole-second clock readings can end the wait up to a second early.
  if [ -n "$WAIT" ]; then
    LEFT=$((WAIT - WAITED))
    if [ "$LEFT" -le 0 ]; then
      echo "$SAY: busy: the lock is held by ${WHO:-another run}; not run." >&2
      exit 75
    fi
  fi
  # No owner file yet: the holder is between making the lock and writing it. Said once; its name comes when it is
  # written.
  if [ -z "$SAID" ] || { [ -n "$WHO" ] && [ "$WHO" != "$SAID" ]; }; then
    echo "$SAY: waiting for ${WHO:-another run}..." >&2; SAID=${WHO:-someone}
  fi
  POLL=${TILT_LOCK_POLL:-30}
  [ -n "$WAIT" ] && [ "$LEFT" -lt "$POLL" ] && POLL=$LEFT
  sleep "$POLL"
  WAITED=$((WAITED + POLL))
done
# Written aside, then renamed in (one step): a waiting run never reads half a pid ("12" of 12345), finds no such
# process and takes a live lock over. Linux lets a read see a file half written.
if ! { echo $$ > "$LOCK/pid.$$" && mv -f "$LOCK/pid.$$" "$LOCK/pid"; } 2>/dev/null; then
  rm -rf "$LOCK"
  echo "$SAY: could not write the pid in $LOCK; let the lock go." >&2
  exit 74
fi
echo "$(basename "$(git rev-parse --show-toplevel 2>/dev/null || pwd)") pid $$" > "$LOCK/owner.$$" && mv -f "$LOCK/owner.$$" "$LOCK/owner"
# Let go only while the lock is still ours, under the guard: the look and the move are one step, so a late release
# can never remove the next holder's new lock.
trap 'python3 -c "$LOCKPY" release "$LOCK" $$ "$SAY"' EXIT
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
