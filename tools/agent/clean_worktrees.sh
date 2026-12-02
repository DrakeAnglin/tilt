#!/bin/sh
# Remove the worktrees under .claude/worktrees/ whose pull request is merged or closed, and trim the rest.
#   tools/agent/clean_worktrees.sh            remove them (and their local branches and build folders)
#   tools/agent/clean_worktrees.sh --dry-run  only say what would go
# The pull request is looked up both ways: by the worktree's branch name (every one it has), and, unless
# that found an open one, by the worktree's HEAD commit (the app names the local branch worktree-<x> while
# the pull request's branch is often <x>; a detached HEAD has no name): pull requests whose head commit is
# exactly HEAD. An open pull request with this head, under any branch name or base, keeps the worktree.
# A worktree is kept when anything in it could be lost: uncommitted changes, commits that never
# reached its pull request, or no pull request at all. A detached HEAD goes like any other worktree when
# its commit is a finished pull request's head; a branch is deleted only when there is one.
# Session locks (git worktree lock, "claude session <name> (pid <n> ...)"): a lock whose pid is gone is
# stale, so it is taken off and the worktree goes. A lock whose pid is alive, or with no pid in it, keeps
# the worktree ("a session is in it"): a session cannot lose the folder it is standing in. The worktree
# this runs from is kept for the same reason: it goes on a later run.
# Every kept worktree loses its firmware/*/build folders (a cache: build.sh makes them again), except the
# one this runs from and one a live session holds while its pull request is not merged or closed (that
# session may still build). Trimming happens only while holding the build lock (the one build_lock.sh takes),
# through lock.sh --wait 0, or when TILT_BUILD_LOCK_HELD=1 says the caller holds it; a live build skips the trim
# for the rest of the run. One cleaner at a time: the script starts itself again under its own lock
# (clean-worktrees.lock in the Git folder), through lock.sh --wait 0 too; a live run means this one is skipped.
# Both locks are stale only when their process is gone (lock.sh), never because a run is long.
# Runs at the start of every session (.claude/settings.json), after every merge (merge_pr.sh), and from
# build_lock.sh when the disk is nearly full.
set -u
DRY=""
[ "${1:-}" = --dry-run ] && DRY=1

COMMON=$(git rev-parse --path-format=absolute --git-common-dir 2>/dev/null) || exit 0
ROOT=$(dirname "$COMMON")
HERE=$(git rev-parse --show-toplevel 2>/dev/null || true)
DIR="$ROOT/.claude/worktrees"
[ -d "$DIR" ] || exit 0

# One cleaner at a time (several sessions can start together): start again under the lock, once; the marker
# says this run already holds it.
LOCK="$COMMON/clean-worktrees.lock"
LOCKSH="$(dirname "$0")/lock.sh"
if [ "${TILT_CLEAN_LOCK_TAKEN:-}" != "$LOCK" ]; then
  RC=0
  TILT_CLEAN_LOCK_TAKEN=$LOCK TILT_LOCK_SAY=clean_worktrees "$LOCKSH" --wait 0 "$LOCK" sh "$0" "$@" || RC=$?
  [ "$RC" = 75 ] && { echo "clean_worktrees: another run is going; skipped."; exit 0; }
  exit "$RC"
fi
BLOCK=${TILT_BUILD_LOCK:-/tmp/tilt-idf-build.lock}
BUILD=""  # held (the caller holds the build lock) | busy (a build is running) | "" (take it for each trim)
[ "${TILT_BUILD_LOCK_HELD:-}" = 1 ] && BUILD=held

# Remove the build folders of a worktree that stays. The build lock is taken for the removal only, and given back
# right away, so a build does not wait on the GitHub calls for the next worktrees.
trim() {
  ls -d "$WT"/firmware/*/build >/dev/null 2>&1 || return 0
  if [ -n "$DRY" ]; then echo "would trim $NAME: build folders"; return; fi
  [ "$BUILD" = busy ] && return 0
  if [ "$BUILD" = held ]; then
    rm -rf "$WT"/firmware/*/build && echo "trimmed $NAME: build folders"
    return 0
  fi
  RC=0
  ERR=$(TILT_LOCK_SAY=clean_worktrees "$LOCKSH" --wait 0 "$BLOCK" rm -rf "$WT"/firmware/*/build 2>&1) || RC=$?
  case "$RC" in
    0) echo "trimmed $NAME: build folders" ;;
    75) BUILD=busy
        echo "clean_worktrees: a build is running ($(cat "$BLOCK/owner" 2>/dev/null || echo build lock held)); build folders not trimmed this run." ;;
    *) echo "clean_worktrees: could not trim $NAME: $ERR" ;;
  esac
  return 0
}

# Sets PR to "<number> <state> <head>" (empty when there is none). Fails when GitHub cannot be asked.
# One rule: an open one wins. First every pull request of the branch (newest first); an open one decides.
# Otherwise the search by head commit, where only one whose head is exactly HEAD counts; an open one decides.
# Otherwise the branch's newest, else the first by head commit. A finished answer is never enough to remove
# on when the search could not be asked.
find_pr() {
  PR="" BYBR="" BYSHA=""
  if [ -n "$BR" ]; then
    BYBR=$(gh pr list --head "$BR" --state all --json number,state,headRefOid --jq '.[] | "\(.number) \(.state) \(.headRefOid)"' </dev/null 2>/dev/null) || return 1
    PR=$(printf '%s\n' "$BYBR" | awk '$2 == "OPEN" { print; exit }')
    [ -n "$PR" ] && return 0
  fi
  BYSHA=$(gh pr list --state all --search "$HEAD" --json number,state,headRefOid --jq '.[] | "\(.number) \(.state) \(.headRefOid)"' </dev/null 2>/dev/null) || return 1
  BYSHA=$(printf '%s\n' "$BYSHA" | awk -v h="$HEAD" '$3 == h')
  PR=$(printf '%s\n' "$BYSHA" | awk '$2 == "OPEN" { print; exit }')
  [ -n "$PR" ] && return 0
  PR=$(printf '%s\n%s\n' "$BYBR" "$BYSHA" | awk 'NF { print; exit }')
}

git -C "$ROOT" worktree prune
US=$(printf '\037')
# One line per worktree: path, branch (empty when detached), "locked" or empty, the lock's reason.
LIST=$(git -C "$ROOT" worktree list --porcelain | awk -v s="$US" '
  function out() { if (p != "") print p s b s l s r; p = b = l = r = "" }
  /^worktree / { out(); p = substr($0, 10) }
  /^branch / { b = substr($0, 19) }
  /^locked/ { l = "locked"; r = substr($0, 8) }
  END { out() }')

while IFS="$US" read -r WT BR LOCKED REASON; do
  case "$WT" in "$DIR"/*) ;; *) continue ;; esac
  NAME=${WT#"$DIR"/}
  keep() { echo "keep   $NAME: $1"; }
  [ "$WT" = "$HERE" ] && { keep "this session is in it"; continue; }
  HEAD=$(git -C "$WT" rev-parse HEAD </dev/null)
  SESSION=""  # live | stale | "" (no lock)
  if [ -n "$LOCKED" ]; then
    LPID=$(printf '%s\n' "$REASON" | sed -n 's/.*(pid \([0-9][0-9]*\).*/\1/p')
    if [ -n "$LPID" ] && ! kill -0 "$LPID" 2>/dev/null; then SESSION=stale; else SESSION=live; fi
  fi
  if [ "$SESSION" = live ]; then
    keep "a session is in it"
    # Its build folders go only when its pull request is finished: otherwise the session may still build.
    find_pr && [ -n "$PR" ] && case "$PR" in *" MERGED "*|*" CLOSED "*) trim ;; esac
    continue
  fi
  [ -z "$(git -C "$WT" status --porcelain </dev/null 2>/dev/null)" ] || { keep "uncommitted changes"; trim; continue; }
  find_pr || { keep "could not ask GitHub"; trim; continue; }
  [ -n "$PR" ] || { keep "no pull request for ${BR:-detached HEAD $HEAD}"; trim; continue; }
  set -- $PR
  case "$2" in MERGED|CLOSED) ;; *) keep "pull request #$1 is $2"; trim; continue ;; esac
  [ "$HEAD" = "$3" ] || { keep "has commits that are not in pull request #$1"; trim; continue; }
  if [ -n "$DRY" ]; then echo "would remove $NAME (#$1 $2)"; continue; fi
  [ "$SESSION" = stale ] && { git -C "$ROOT" worktree unlock "$WT" </dev/null; echo "unlocked $NAME: its session (pid $LPID) is gone"; }
  # Build folders are ignored by Git, so remove them first; then the worktree and its branch.
  rm -rf "$WT"/firmware/*/build "$WT"/firmware/*/managed_components "$WT"/app/Tilt/build*
  if git -C "$ROOT" worktree remove --force "$WT" </dev/null; then
    [ -n "$BR" ] && { git -C "$ROOT" branch -D "$BR" >/dev/null 2>&1 || true; }
    echo "removed $NAME (#$1 $2)"
  else
    keep "git could not remove it"
  fi
done <<EOF
$LIST
EOF
