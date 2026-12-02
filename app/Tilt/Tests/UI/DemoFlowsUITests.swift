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
        app.tap(app.staticTexts["Living Room (Demo)"].firstMatch, "the room's card")
        app.tap(app.button(startingWith: "Left,"), "the Left blind's card on the room's page")
        app.tap(app.button("Close Down"), "Close Down in the blind's drawer")
        app.wait(app.text("Closed, slats down"), "the blind closed down", timeout: 25)
        app.tap(app.button("Open"), "Open in the drawer")
        let slider = app.sliders.firstMatch
        app.wait(slider, "the drawer's slider")
        slider.adjust(toNormalizedSliderPosition: 0.8)
        app.wait(app.text("60% toward up"), "the blind sent to the slider's tilt", timeout: 25)
        app.swipeDown(velocity: .fast)
        // the room's bar: hold Close All for its choices, then pick a tilt
        app.hold(app.button("Close All"), "Close All on the room's page", opens: app.button("Set Tilt…"))
        app.pick(app.button("Set Tilt…"), "Set Tilt in the hold menu")
        app.wait(app.button("Move"), "the position sheet")
        app.sliders.firstMatch.adjust(toNormalizedSliderPosition: 0.25)
        app.tap(app.button("Move"), "Move in the position sheet")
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
        app.tap(app.button("Move"), "Move")
    }

    func testASchedule() {
        launch()
        app.tab("Automations")
        app.tap(app.button("Run now"), "run the demo's Schedule now")
        app.tap(app.button("New Schedule"), "New Schedule")
        // ADR 0007: new Schedules are Light triggers only
        app.wait(app.text("Runs when the controller's solar panel"), "a Light trigger is the first choice")
        app.tap(app.button(startingWith: "Starts"), "the Starts picker")
        app.pick(app.button("When it gets dark"), "when it gets dark")
        app.tap(app.button(startingWith: "Exactly then, Increment"), "a few minutes later")
        app.wait(app.button(startingWith: "5 min after"), "the Stepper on 5 min after")      // ScheduleEditing.offsetText
        let monday = app.button("M")
        app.reach(monday, "Monday")
        let onMondays = monday.isSelected
        app.tap(monday, "not on Mondays")
        XCTAssertTrue(monday.wait(for: \.isSelected, toEqual: !onMondays, timeout: 15), "Monday changes when tapped")
        app.tap(app.button(startingWith: "Tilt"), "the Tilt picker")
        app.pick(app.button("Other"), "a tilt of my own")
        app.wait(app.sliders.firstMatch, "the tilt slider")
        app.sliders.firstMatch.adjust(toNormalizedSliderPosition: 0.75)
        app.flip("All Blinds")
        // every blind starts picked: a tap takes Middle off, and its check (Selected) goes
        let middle = app.button("Middle")
        app.reach(middle, "the Middle blind")
        let picked = middle.isSelected
        app.tap(middle, "the Middle blind")
        XCTAssertTrue(middle.wait(for: \.isSelected, toEqual: !picked, timeout: 15), "the Middle blind changes when tapped")
        app.tap(app.button("Save"), "Save")
        // edit it, then delete it
        let mine = app.buttons.matching(NSPredicate(format: "label CONTAINS 'min after'")).firstMatch
        app.tap(mine, "the new schedule")
        app.wait(app.navigationBars["Schedule"], "the schedule, to edit")
        app.tap(app.button(startingWith: "Starts"), "the Starts picker")
        app.pick(app.button("When it gets light"), "when it gets light")
        app.tap(app.button(startingWith: "Gently, over"), "the gentle picker")
        app.pick(app.button("10 min"), "over 10 minutes")
        app.tap(app.button("Save"), "Save")
        app.tap(mine, "the schedule again")
        app.tap(app.button("Delete Schedule"), "Delete Schedule")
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
        app.tap(app.button("New Scene"), "New Scene under the rooms")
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
        app.tap(app.button(startingWith: "Appearance"), "the Appearance picker")
        app.pick(app.button("Dark"), "dark mode")
        app.wait(app.button(startingWith: "Appearance, Dark"), "the Appearance picker on Dark")
        app.flip("Developer Mode")
        app.wait(app.switches["Beta Firmware"].firstMatch, "the developer's choices")
        // the controller's settings, then one blind's
        app.tap(app.button(startingWith: "Living Room (Demo)"), "the demo room in Settings", shows: app.navigationBars["Living Room (Demo)"])
        app.tap(app.button(startingWith: "Developer"), "the controller's Developer page")
        let developer = app.navigationBars["Developer"]
        app.wait(developer, "the Developer page")
        // Back: each page's own back button, so a second tap is only ever on the page that did not close.
        app.tap(developer.buttons.element(boundBy: 0), "back from the Developer page", closes: developer)
        app.tap(app.button(startingWith: "Left"), "the Left blind's settings")
        app.retype(app.textFields.firstMatch, "Left2\n", "the blind's name")
        let blind = app.navigationBars.matching(NSPredicate(format: "identifier BEGINSWITH 'Left'")).firstMatch
        app.tap(blind.buttons.element(boundBy: 0), "back from the blind's settings", closes: blind)
        app.wait(app.button(startingWith: "Left2"), "the blind renamed")
    }

    func testSetupOnADemoBlind() {
        launch("-wizarddemo")
        for step in ["Save Closed Up", "Save Open", "Save Closed Down"] { app.tap(app.button(step), step) }
        app.wait(app.text("Left is ready"), "the blind is ready", timeout: 30)
        app.tap(app.button("Close Up"), "try Close Up")
        app.tap(app.button("Redo Setup"), "Redo Setup")
        app.tap(app.button("Save Closed Up"), "the first step again")
        app.tap(app.button("Back"), "Back a step")
    }
}
