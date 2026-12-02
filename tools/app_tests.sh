#!/bin/sh
# Run the app's tests: builds the shared code (and the app's Apple Home code) with the tests and runs them on the Mac,
# then runs the iPhone-only checks in an iPhone simulator (HomeKit is not in the Mac's SDK), then the Xcode tests
# (Tests/Unit and Tests/UI: the TiltTests and TiltUITests targets) on a simulator of their own, "Tilt tests".
# TILT_APP_TEST_RESULTS=<folder> keeps the Xcode tests' evidence there: xcodebuild.log, written as it runs, and the
# result bundle Tilt.xcresult (the App release dry run uploads it when it fails). Not set: nothing is kept.
# One run at a time on a Mac: two worktrees would share the iPhone simulator (the first to finish shuts it down under
# the other) and "Tilt tests", and fight for the CPU the UI tests need. So the whole script runs under the lock
# /tmp/tilt-app-tests.lock (TILT_APP_TESTS_LOCK sets another), through tools/agent/lock.sh: a second run waits its turn.
set -e
LOCK=${TILT_APP_TESTS_LOCK:-/tmp/tilt-app-tests.lock}
if [ "${TILT_APP_TESTS_LOCKED:-}" != "$LOCK" ]; then
  TILT_APP_TESTS_LOCKED=$LOCK TILT_LOCK_SAY=app_tests exec "$(dirname "$0")/agent/lock.sh" "$LOCK" "$0" "$@"
fi
RES=${TILT_APP_TEST_RESULTS:-}
if [ -n "$RES" ]; then mkdir -p "$RES"; RES=$(cd "$RES" && pwd); fi
cd "$(dirname "$0")/../app/Tilt"
OUT=$(mktemp -d)
# Design.swift is colors (UIKit, iPhone only): the tests do not need it.
swiftc -o "$OUT/tilt-tests" $(ls Shared/*.swift | grep -v Design.swift) Tilt/HomeSetup.swift Tests/main.swift 2>"$OUT/errors" || { cat "$OUT/errors"; exit 1; }
# The shared wire fixture: made from the firmware and checked by both sides.
"$OUT/tilt-tests" ../../firmware/blinds_matter/test/wire
# The iPhone side: Apple's add-to-Home request, built and checked in an iPhone simulator (a running one, or the first
# one there is, started for this and shut down after, so the Xcode tests share the Mac with one simulator only). The
# iOS version is the app's (its IPHONEOS_DEPLOYMENT_TARGET).
STARTED=""
SIM=$(xcrun simctl list devices booted | sed -n 's/.*iPhone.*(\([0-9A-F-]\{36\}\)) (Booted).*/\1/p' | head -1)
if [ -z "$SIM" ]; then
  SIM=$(xcrun simctl list devices available | sed -n 's/.*iPhone.*(\([0-9A-F-]\{36\}\)) (Shutdown).*/\1/p' | head -1)
  [ -n "$SIM" ] || { echo "no iPhone simulator: install one in Xcode (Settings, Components)"; exit 1; }
  echo "starting an iPhone simulator for the iPhone checks"; xcrun simctl boot "$SIM"; STARTED=1
fi
IOS=$(sed -n 's/.*IPHONEOS_DEPLOYMENT_TARGET = \([0-9.]*\);.*/\1/p' Tilt.xcodeproj/project.pbxproj | head -1)
SDK=$(xcrun --sdk iphonesimulator --show-sdk-path)
SDKROOT="$SDK" swiftc -target "$(uname -m)-apple-ios$IOS-simulator" -sdk "$SDK" -o "$OUT/tilt-iphone-tests" Tilt/HomeSetup.swift Tests/iPhone/main.swift 2>"$OUT/errors" || { cat "$OUT/errors"; exit 1; }
RC=0
xcrun simctl spawn "$SIM" "$OUT/tilt-iphone-tests" || RC=$?
# One that is already down is fine: it was only started for the checks.
[ -z "$STARTED" ] || xcrun simctl shutdown "$SIM" || true
[ "$RC" = 0 ] || exit "$RC"

# The Xcode tests, on their own simulator: a test run replaces the app there and clears its saved settings, so never
# on one the owner uses. Signed to run locally (no account: CI has none; an unsigned build gets no Keychain), one
# binary per target (no debug dylib) for coverage, and one test at a time, so each test prints one
# "Test Case '…' passed|failed" line for the coverage gate.
TSIM=$(xcrun simctl list devices available | sed -n 's/^ *Tilt tests (\([0-9A-F-]\{36\}\)).*/\1/p' | head -1)
if [ -z "$TSIM" ]; then
  TYPE=$(xcrun simctl list devicetypes | sed -n 's/^iPhone.*(\(com\.apple\.CoreSimulator\.SimDeviceType\.[^)]*\))$/\1/p' | head -1)
  echo "making the iPhone simulator \"Tilt tests\" for the Xcode tests"; TSIM=$(xcrun simctl create "Tilt tests" "$TYPE")
fi
# Started and ready before the tests: left to xcodebuild on a new one, the UI test runner timed out on CI waiting for
# it ("Timed out waiting for AX loaded notification"). A plain keyboard (no predictions, autocorrect or first-use
# swipe-typing tip): the first keyboard on a new one hung testAScene's typing (#336).
xcrun simctl bootstatus "$TSIM" -b >/dev/null
for K in KeyboardPrediction KeyboardAutocorrection KeyboardCheckSpelling KeyboardShowPredictionBar; do
  xcrun simctl spawn "$TSIM" defaults write com.apple.Preferences "$K" -bool NO
done
xcrun simctl spawn "$TSIM" defaults write com.apple.Preferences DidShowContinuousPathIntroduction -bool YES
# Apple Intelligence's intelligencetasksd traps on every start on the simulator (an XPC entitlement check), and launchd
# keeps starting it again: in a failed dry run it crashed 17 times while the first UI test waited 60 s for Tilt's
# process ID, which came 2.5 minutes late (#365). Tilt does not use it, so the script tries to turn it off on
# "Tilt tests" (disable lasts through a restart) and stop it now; a second run finds it already gone. user/foreground
# is the domain launchctl names on the simulator. The state goes in the log, so a run shows whether it took. Not a
# test: a runtime that refuses it still runs every test (#367 watches whether it helps).
D=user/foreground/com.apple.intelligencetasksd
xcrun simctl spawn "$TSIM" launchctl disable "$D" || true
xcrun simctl spawn "$TSIM" launchctl bootout "$D" 2>/dev/null || true
xcrun simctl spawn "$TSIM" launchctl print-disabled user/foreground | grep intelligencetasksd || true
LOG="${RES:-$OUT}/xcodebuild.log"
: >"$LOG"
# One xcodebuild call, with the flags every call takes, its output added to the log.
xcb() {
  A=$1; shift
  xcodebuild "$A" -project Tilt.xcodeproj -scheme Tilt -destination "id=$TSIM" -derivedDataPath "$OUT/xcode" \
    -parallel-testing-enabled NO CODE_SIGN_IDENTITY=- CODE_SIGN_STYLE=Manual DEVELOPMENT_TEAM= ENABLE_DEBUG_DYLIB=NO "$@" >>"$LOG" 2>&1
}
APP="$OUT/xcode/Build/Products/Debug-iphonesimulator/Tilt.app"
# Tilt's first install and start on a new simulator is the slow one: the first UI test once gave up on it ("does not
# have a process ID", #365). So it is paid here, before any test runs. Each simctl step is cut off after
# TILT_APP_START_SECONDS (120): perl's alarm stays on through exec, and no Mac has a timeout command. The launch drops
# coverage.sh's profile path: this start is not a test, its counts are not the tests'.
limit() { perl -e 'alarm shift; exec @ARGV or die "$ARGV[0]: $!\n"' "${TILT_APP_START_SECONDS:-120}" "$@"; }
start_app() {
  limit xcrun simctl install "$TSIM" "$APP" >>"$OUT/start.log" 2>&1 &&
    limit env -u SIMCTL_CHILD_LLVM_PROFILE_FILE xcrun simctl launch "$TSIM" app.tilt.blinds -testrun >>"$OUT/start.log" 2>&1 &&
    { limit xcrun simctl terminate "$TSIM" app.tilt.blinds >>"$OUT/start.log" 2>&1 || true; }
}
# Build, start the app once, then test: one line before each part, so a log that stops shows where.
xtest() {
  echo "building the app and its tests"
  xcb build-for-testing || return
  echo "starting the app once on \"Tilt tests\""
  # Not a test, so a second try hides nothing: "Tilt tests" is started again first.
  if ! start_app; then
    echo "the app did not start; starting \"Tilt tests\" again and trying once more"
    xcrun simctl shutdown "$TSIM" || true
    xcrun simctl bootstatus "$TSIM" -b >/dev/null
    start_app || { echo "the app did not start on \"Tilt tests\"; simctl said:"; cat "$OUT/start.log"; rm -rf "$OUT/xcode"; exit 1; }
  fi
  echo "running the Xcode tests"
  # A test that hangs fails by name after 15 minutes, not at the job's limit (the slowest passing one took 392 s).
  set --
  [ -z "$RES" ] || { rm -rf "$RES/Tilt.xcresult"; set -- -resultBundlePath "$RES/Tilt.xcresult"; }
  xcb test-without-building -test-timeouts-enabled YES -default-test-execution-time-allowance 900 \
    -maximum-test-execution-time-allowance 900 "$@"
}
set +e
xtest
RC=$?
# On CI xcodebuild once could not see "Tilt tests" just after it started, and ran no test (#346): one more try.
if [ "$RC" != 0 ] && grep -q "Unable to find a device matching" "$LOG"; then
  echo "xcodebuild found no \"Tilt tests\" simulator; trying once more"; xcrun simctl list devices | grep "Tilt tests"
  xcrun simctl bootstatus "$TSIM" -b >/dev/null
  xtest
  RC=$?
fi
set -e
# Each "Test Case" line is printed here once only: the coverage gate counts them.
grep -E "^Test Case '.*' (passed|failed)|error:" "$LOG" || true
if [ "$RC" != 0 ]; then
  echo "xcodebuild failed ($RC); the end of its log:"; tail -40 "$LOG" | grep -v "^Test Case '" || true
  # What each failed build command printed (a compiler crash says nothing with "error:" in it).
  awk 'NR==FNR { if (/^The following build commands failed:/) f=1; else if (f && /^\t/) { sub(/^\t/, ""); bad[$0]=1 }; next }
       ($0 in bad) { n=400; print "---- " $0; next }
       n > 0 && !/^SwiftCompile normal|^    cd |^ *$|builtin-Swift/ { n--; print substr($0, 1, 300) }' "$LOG" "$LOG" | head -80
  # A compile error can be in the result bundle only, not in the log.
  for R in "$OUT"/xcode/Logs/Test/*.xcresult ${RES:+"$RES/Tilt.xcresult"}; do
    [ -d "$R" ] && xcrun xcresulttool get build-results --path "$R" 2>/dev/null | grep -E '"(message|sourceURL)"' | head -40 || true
  done
fi
tail -1 "$LOG" | grep -v "^Test Case '" || true
rm -rf "$OUT/xcode"
exit "$RC"
