// The main flows on the demo room, as a person taps through them in a test run (-testrun): a room and one blind,
// every room at once, Schedules, Scenes, Settings, and blind setup. Nothing here needs a controller, a hub or an
// iCloud account.
import XCTest

final class DemoFlowsUITests: XCTestCase {
    private var app: XCUIApplication!
    override func setUp() {
        continueAfterFailure = false
        app = XCUIApplication()
        app.launchArguments = ["-testrun"]
    }
    /// Close the app this test started: left to the next test's launch (a new XCUIApplication), it once could not be
    /// closed on CI, and the next test failed before it began (#346).
    override func tearDown() {
        if app.state != .notRunning { app.terminate() }
        XCTAssertTrue(app.wait(for: .notRunning, timeout: 60), "the app is closed before the next test")
    }
    private func launch(_ more: String...) {
        app.launchArguments += more
        app.launch()
        XCTAssertTrue(app.staticTexts["Living Room (Demo)"].firstMatch.waitForExistence(timeout: 20), "the demo room is on the Blinds tab")
    }

    func testARoomAndOneBlind() {
        launch()
        app.tap(app.staticTexts["Living Room (Demo)"].firstMatch, "the room's card", shows: app.button(startingWith: "Left,"))
        app.tap(app.button(startingWith: "Left,"), "the Left blind's card on the room's page", shows: app.button("Close Down"))
        app.tap(app.button("Close Down"), "Close Down in the blind's drawer", shows: app.button(startingWith: "Left, Closed, slats down"))
        app.tap(app.button("Open"), "Open in the drawer", shows: app.button(startingWith: "Left, Open"))
        let slider = app.sliders.firstMatch
        app.slide(slider, to: 0.8, "the drawer's slider")
        // The slider lands near 0.8, not on it (79, not 60, in #388's pull request): the blind goes where the slider
        // reads. Not a look for "60% toward up": the Right card reads that too. Wait for the Left card to read the
        // slider's tilt with the move over (no Stop in the drawer).
        let left = app.button(startingWith: "Left,"), stop = app.button(startingWith: "Stop")
        let there = NSPredicate { _, _ in
            !stop.exists && left.label.hasPrefix("Left, \(slider.value as? String ?? "?")% toward up")
        }
        XCTAssertEqual(XCTWaiter().wait(for: [XCTNSPredicateExpectation(predicate: there, object: nil)], timeout: 30), .completed,
                       "the blind goes to the slider's tilt; the card reads \(left.label), the slider \(slider.value ?? "nothing")")
        let sent = left.label
        app.closeDrawer("the blind's drawer")
        // The close drags the grab bar, never the picture: the blind stays where the slider sent it (#388).
        // A snapshot, and only a label that reads: while the room's page redraws after the close, a look at the card
        // can come back empty for a moment, which is not a move (seen on CI in #388's pull request).
        let moved = XCTNSPredicateExpectation(predicate: NSPredicate { _, _ in
            guard let now = (try? left.snapshot())?.label, !now.isEmpty else { return false }
            return now != sent
        }, object: nil)
        XCTAssertEqual(XCTWaiter().wait(for: [moved], timeout: 3), .timedOut, "the drawer's close moved the blind: \(sent), now \(left.label)")
        XCTAssertTrue(app.button("Close All").isHittable, "Close All can be pressed once the drawer is closed")
        XCTAssertEqual(left.label, sent, "the Left card after the drawer's close")
        // the room's bar: hold Close All for its choices, then pick a tilt
        app.hold(app.button("Close All"), "Close All on the room's page", opens: app.button("Set Tilt…"))
        app.pick(app.button("Set Tilt…"), "Set Tilt in the hold menu")
        app.wait(app.button("Move"), "the position sheet")
        app.slide(app.sliders.firstMatch, to: 0.25, "the position sheet's slider")
        app.tap(app.button("Move"), "Move in the position sheet", closes: app.button("Move"))
        app.tap(app.button("Close All"), "Close All")
        app.stopIfMoving()
    }

    func testEveryRoomFromTheHomePage() {
        launch()
        app.tap(app.button("Close All"), "Close All on the home page")
        app.stopIfMoving()
        app.hold(app.button("Open All"), "Open All, held", opens: app.button("Over 10 Minutes"))
        app.pick(app.button("Over 10 Minutes"), "a gentle open")
        // one room's own bar on its card
        app.hold(app.button("Close"), "the card's Close, held", opens: app.button("Set Tilt…"))
        app.pick(app.button("Set Tilt…"), "Set Tilt in the card's hold menu")
        app.tap(app.button("Move"), "Move", closes: app.button("Move"))
    }

    func testASchedule() {
        launch()
        app.tab("Automations")
        app.tap(app.button("Run now"), "run the demo's Schedule now")
        app.tap(app.button("New Schedule"), "New Schedule", shows: app.navigationBars["New Schedule"])
        // ADR 0007: new Schedules are Light triggers only
        app.wait(app.text("Runs when the controller's solar panel"), "a Light trigger is the first choice")
        app.tap(app.button(startingWith: "Starts"), "the Starts picker", shows: app.button("When it gets dark"))
        app.pick(app.button("When it gets dark"), "when it gets dark")
        app.tap(app.button(startingWith: "Exactly then, Increment"), "a few minutes later", shows: app.button(startingWith: "5 min after"))   // ScheduleEditing.offsetText
        let monday = app.button("M")
        app.reach(monday, "Monday")
        let onMondays = monday.isSelected
        app.tap(monday, "not on Mondays")
        XCTAssertTrue(monday.wait(for: \.isSelected, toEqual: !onMondays, timeout: 15), "Monday changes when tapped")
        app.tap(app.button(startingWith: "Tilt"), "the Tilt picker", shows: app.button("Other"))
        app.pick(app.button("Other"), "a tilt of my own")
        // Other starts the tilt at 50 (0.75 on the slider): the goal is away from it, so the check can fail.
        app.slide(app.sliders.firstMatch, to: 0.25, "the tilt slider")
        app.flip("All Blinds")
        // every blind starts picked: a tap takes Middle off, and its check (Selected) goes
        let middle = app.button("Middle")
        app.reach(middle, "the Middle blind")
        let picked = middle.isSelected
        app.tap(middle, "the Middle blind")
        XCTAssertTrue(middle.wait(for: \.isSelected, toEqual: !picked, timeout: 15), "the Middle blind changes when tapped")
        app.tap(app.button("Save"), "Save", closes: app.navigationBars["New Schedule"])
        // edit it, then delete it
        let mine = app.buttons.matching(NSPredicate(format: "label CONTAINS 'min after'")).firstMatch
        let editor = app.navigationBars["Schedule"]
        app.tap(mine, "the new schedule", shows: editor)
        app.tap(app.button(startingWith: "Starts"), "the Starts picker", shows: app.button("When it gets light"))
        app.pick(app.button("When it gets light"), "when it gets light")
        app.tap(app.button(startingWith: "Gently, over"), "the gentle picker", shows: app.button("10 min"))
        app.pick(app.button("10 min"), "over 10 minutes")
        app.tap(app.button("Save"), "Save", closes: editor)
        app.tap(mine, "the schedule again", shows: editor)
        app.tap(app.button("Delete Schedule"), "Delete Schedule", closes: editor)
        XCTAssertTrue(mine.waitForNonExistence(timeout: 15), "the schedule is gone")
    }

    /// Save the Scene editor once it can be saved, and wait for it to close.
    private func save() {
        let save = app.navigationBars["Scene"].buttons["Save"]
        app.wait(save, "the Scene editor's Save")
        XCTAssertTrue(save.wait(for: \.isEnabled, toEqual: true, timeout: 30), "Save can be tapped")
        // Tapped again only while the editor is still up, so it can never save twice.
        app.tap(save, "the Scene editor's Save", closes: app.navigationBars["Scene"], timeout: 30)
    }

    func testAScene() {
        launch()
        app.tap(app.button("New Scene"), "New Scene under the rooms", shows: app.textFields["Name"].firstMatch)
        app.retype(app.textFields["Name"].firstMatch, "Evening", "the Scene's name")
        app.flip("Left")
        save()
        app.tap(app.button("Evening"), "run the new Scene")
        app.hold(app.button("Evening"), "the new Scene, held", opens: app.button("Edit"))
        app.pick(app.button("Edit"), "Edit in the hold menu")
        app.retype(app.textFields["Name"].firstMatch, "Evening Glow", "the name to change")
        save()
        app.hold(app.button("Evening Glow"), "the renamed Scene, held", opens: app.button("Delete"))
        app.pick(app.button("Delete"), "Delete in the hold menu")
        XCTAssertTrue(app.button("Evening Glow").waitForNonExistence(timeout: 15), "the Scene is gone")
    }

    func testSettings() {
        launch()
        app.tab("Settings")
        app.retype(app.textFields["Name"].firstMatch, "Sam\n", "the display name")
        app.tap(app.button(startingWith: "Appearance"), "the Appearance picker", shows: app.button("Dark"))
        app.pick(app.button("Dark"), "dark mode")
        app.wait(app.button(startingWith: "Appearance, Dark"), "the Appearance picker on Dark")
        app.flip("Developer Mode")
        app.wait(app.switches["Beta Firmware"].firstMatch, "the developer's choices")
        // the controller's settings, then one blind's
        app.tap(app.button(startingWith: "Living Room (Demo)"), "the demo room in Settings", shows: app.navigationBars["Living Room (Demo)"])
        let developer = app.navigationBars["Developer"]
        app.tap(app.button(startingWith: "Developer"), "the controller's Developer page", shows: developer)
        // Back: each page's own back button, so a second tap is only ever on the page that did not close.
        app.tap(developer.buttons.element(boundBy: 0), "back from the Developer page", closes: developer)
        let blind = app.navigationBars.matching(NSPredicate(format: "identifier BEGINSWITH 'Left'")).firstMatch
        app.tap(app.button(startingWith: "Left"), "the Left blind's settings", shows: blind)
        app.retype(app.textFields.firstMatch, "Left2\n", "the blind's name")
        app.tap(blind.buttons.element(boundBy: 0), "back from the blind's settings", closes: blind)
        app.wait(app.button(startingWith: "Left2"), "the blind renamed")
    }

    func testSetupOnADemoBlind() {
        launch("-wizarddemo")
        // Each tap checks the next step's words, not the next button: that one reads "Turning…" until the blind holds
        // still. A second tap goes only while the tapped button is still there, so no mark is saved twice (#388).
        app.tap(app.button("Save Closed Up"), "Save Closed Up", shows: app.text("STEP 2 OF 3"))
        app.tap(app.button("Save Open"), "Save Open", shows: app.text("STEP 3 OF 3"))
        app.tap(app.button("Save Closed Down"), "Save Closed Down", shows: app.text("Left is ready"))
        app.tap(app.button("Close Up"), "try Close Up", shows: app.text("Closed, slats up"))
        app.tap(app.button("Redo Setup"), "Redo Setup", shows: app.text("STEP 1 OF 3"))
        app.tap(app.button("Save Closed Up"), "the first step again", shows: app.text("STEP 2 OF 3"))
        app.tap(app.button("Back"), "Back a step", shows: app.text("STEP 1 OF 3"))
    }
}
