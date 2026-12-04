// The app as a person sees it, in a test run (-testrun): the demo room on the Blinds tab, nothing in front of it, and
// nothing kept from one launch to the next.
import XCTest

final class DemoRoomUITests: XCTestCase {
    private var last: XCUIApplication?
    override func setUp() { continueAfterFailure = false }
    /// Close the app this test started: left to the next test's launch, it once could not be closed on CI (#346).
    override func tearDown() {
        guard let last else { return }
        if last.state != .notRunning { last.terminate() }
        XCTAssertTrue(last.wait(for: .notRunning, timeout: 60), "the app is closed before the next test")
    }

    private func launch() -> XCUIApplication {
        let app = XCUIApplication()
        app.launchArguments = ["-testrun"]
        app.launch()
        last = app
        return app
    }
    /// The demo room's card on the Blinds tab.
    private func room(_ app: XCUIApplication) -> XCUIElement { app.staticTexts["Living Room (Demo)"] }
    /// The room's one-line summary under its name, starting with these words.
    private func says(_ app: XCUIApplication, _ words: String) -> XCUIElement {
        app.staticTexts.matching(NSPredicate(format: "label BEGINSWITH %@", words)).firstMatch
    }

    func testTheDemoRoomShowsWithNothingInFrontAndMoves() {
        let app = launch()
        XCTAssertTrue(room(app).waitForExistence(timeout: 20), "the demo room is on the Blinds tab")
        XCTAssertFalse(app.staticTexts["Welcome to Tilt"].exists, "no name sheet")
        // A second tap only if the room's words did not change (Steps.swift).
        app.tap(app.button("Close"), "Close on the room's card", shows: says(app, "Closed"), timeout: 20)
        app.tap(app.button("Open"), "Open on the room's card", shows: says(app, "Open"), timeout: 20)
    }

    func testPullingDownTheBlindsPageKeepsTheRoom() {
        let app = launch()
        XCTAssertTrue(room(app).waitForExistence(timeout: 20))
        room(app).swipeDown(velocity: .slow)     // bare on purpose: the test passes the same whether the pull took (#388)
        XCTAssertTrue(room(app).waitForExistence(timeout: 10), "the room is still there after the pull")
        XCTAssertTrue(says(app, "Mixed tilts").waitForExistence(timeout: 10), "and still says what it said")
    }

    func testDeveloperModeIsOfferedInADeveloperBuild() {
        let app = launch()
        XCTAssertTrue(room(app).waitForExistence(timeout: 20))
        app.tab("Settings")
        XCTAssertTrue(app.switches["Developer Mode"].waitForExistence(timeout: 10), "hidden only with -demo")
    }

    func testNothingIsKeptFromTheLastRun() {
        var app = launch()
        XCTAssertTrue(room(app).waitForExistence(timeout: 20))
        app.tap(app.button("Close"), "Close on the room's card", shows: says(app, "Closed"), timeout: 20)
        app.terminate()
        app = launch()
        XCTAssertTrue(room(app).waitForExistence(timeout: 20))
        XCTAssertEqual(app.staticTexts.matching(identifier: "Living Room (Demo)").count, 1, "the demo room is there once")
        XCTAssertTrue(says(app, "Mixed tilts").waitForExistence(timeout: 20), "the demo room as it starts, not as it was left")
    }
}
