#!/bin/sh
# Run one firmware build at a time on this Mac, across every worktree and session.
#   tools/agent/build_lock.sh firmware/blinds_matter/build.sh
#   tools/agent/build_lock.sh firmware/tilt_hub/build.sh
# ESP-IDF builds take most of the CPU and a few GB of disk each; several at once filled the disk twice.
# The lock is /tmp/tilt-idf-build.lock, taken through lock.sh (next to this script): a live holder is waited for, and
# the lock is stale only when its process is gone, never just because a build is long.
# Before it builds, with under 5 GB free, it runs clean_worktrees.sh (the one next to it, saying the build lock
# is held) to clear finished worktrees and old build folders, then measures again. Still under 3 GB: it prints
# what is free and how to see what holds the disk, and exits 75 without building (one build writes about 1 GB).
# TILT_FREE_GB sets the free space for the tests.
set -u
[ $# -gt 0 ] || { echo "usage: build_lock.sh <command> [args...]" >&2; exit 2; }
LOCK=${TILT_BUILD_LOCK:-/tmp/tilt-idf-build.lock}
# Starts itself again under the lock (lock.sh), once: the marker says this run already holds it.
if [ "${TILT_BUILD_LOCK_TAKEN:-}" != "$LOCK" ]; then
  TILT_BUILD_LOCK_TAKEN=$LOCK TILT_LOCK_SAY=build_lock exec "$(dirname "$0")/lock.sh" "$LOCK" "$0" "$@"
fi
free_gb() { echo "${TILT_FREE_GB:-$(df -k . | awk 'NR == 2 {print int($4 / 1048576)}')}"; }
FREE=$(free_gb)
if [ "$FREE" -lt 5 ]; then
  echo "build_lock: only ${FREE} GB free; clearing finished worktrees and old build folders first." >&2
  TILT_BUILD_LOCK_HELD=1 "$(dirname "$0")/clean_worktrees.sh" >&2
  FREE=$(free_gb)
  if [ "$FREE" -lt 3 ]; then
    echo "build_lock: only ${FREE} GB free, too little for a build (one writes about 1 GB). See what holds the disk:" >&2
    echo "  tools/agent/clean_worktrees.sh --dry-run" >&2
    echo "  du -sh .claude/worktrees/*/firmware/*/build" >&2
    exit 75
  fi
fi
exec "$@"
