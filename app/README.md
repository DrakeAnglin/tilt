# Tilt: the iPhone app

SwiftUI app in [Tilt](Tilt) with a Home Screen widget and Control Center buttons. No server: the phone talks to each
controller through the Tilt Hub over a secured channel (the hub cannot read it), and sets up a new controller over
Bluetooth.

- `Tilt/Tilt/`: the app. `Tilt/Shared/`: code shared with the widget. `Tilt/TiltWidget/`: the widget and controls.
- Open `Tilt/Tilt.xcodeproj` in Xcode and run the `Tilt` scheme.

## Tests

- `tools/app_tests.sh` runs them all: two test programs (`Tilt/Tests/main.swift` on the Mac, `Tilt/Tests/iPhone` in a
  simulator), then the Xcode tests on an iPhone simulator of their own, `Tilt tests` (made the first time).
- One `tools/app_tests.sh` run at a time on a Mac (the lock `/tmp/tilt-app-tests.lock`): a second one waits its turn.
- The Xcode tests build first, then start the app once on `Tilt tests` (its first start on a new simulator is slow),
  then run, each with a 15-minute limit. `TILT_APP_TEST_RESULTS=<folder>` keeps the log and `Tilt.xcresult` there.
  On `Tilt tests` the script tries to turn off `intelligencetasksd`, which crashes over and over on the simulator, and prints whether it is off.
- The Xcode tests: unit tests in `Tilt/Tests/Unit` (the `TiltTests` target) and UI tests in `Tilt/Tests/UI`
  (`TiltUITests`). A new file in either folder is picked up with no project or script edit. In Xcode: pick a
  simulator and choose Product, Test. A UI test acts on the screen only through the steps in `Tilt/Tests/UI/Steps.swift`,
  and `tools/test_tools.py` checks it.
- A test run starts the app with `-testrun` (`Tilt/Tilt/Launch.swift`): it clears the app's saved settings on that
  simulator and keeps keys only in memory, and asks nothing of iCloud, the network, Bonjour or Bluetooth. Only in a
  developer build, only in a simulator.
