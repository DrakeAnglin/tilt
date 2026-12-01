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
    /// Some text on screen that starts with these words.
    private func text(_ words: String) -> XCUIElement { app.staticTexts.matching(NSPredicate(format: "label BEGINSWITH %@", words)).firstMatch }
    private func button(_ label: String) -> XCUIElement { app.buttons[label].firstMatch }
    /// A button whose label starts with these words ("Left, Open" is the Left blind's card, "Starts, At sunrise" a picker).
    private func button(startingWith words: String) -> XCUIElement { app.buttons.matching(NSPredicate(format: "label BEGINSWITH %@", words)).firstMatch }
    /// Long waits: the CI runner is about three times slower than a Mac (#335).
    private func wait(_ e: XCUIElement, _ what: String, timeout: TimeInterval = 30) {
        // The buttons on screen go on the failure's first line: the test log keeps only that line.
        if !e.waitForExistence(timeout: timeout) {
            let shown = app.buttons.allElementsBoundByIndex.map(\.label).filter { !$0.isEmpty }.joined(separator: " | ")
            XCTFail("not on screen: \(what); buttons: \(shown)\n\(app.debugDescription)")
        }
    }
    /// Scroll down to it when it is below the fold (a Form makes its rows only once they are near the screen).
    private func reach(_ e: XCUIElement, _ what: String) {
        if !e.waitForExistence(timeout: 8) || !e.isHittable {
            for _ in 0..<6 where !(e.exists && e.isHittable) { app.swipeUp(velocity: .slow); _ = e.waitForExistence(timeout: 1) }
        }
        wait(e, what)
    }
    /// Tap it, scrolling down to it first when it is below the fold.
    private func tap(_ e: XCUIElement, _ what: String) {
        reach(e, what)
        // A button can be on screen before it can be pressed (a setup step waits for the reading to hold still): a tap
        // then does nothing. On a slow CI runner that is often (#335).
        if !e.isEnabled && !e.wait(for: \.isEnabled, toEqual: true, timeout: 30) { XCTFail("\(what) can never be pressed") }
        e.tap()
    }
    /// Flip a switch (its own knob: a tap on the row's label does not flip it), and once more if the tap was lost.
    /// It looks before every tap: on a slow CI runner a tap can show after the wait, and a second tap would flip the
    /// switch back (#339). Then it checks that the switch stays flipped for a second, so a late tap fails here, by name.
    private func flip(_ name: String) {
        let knob = app.switches[name].firstMatch.switches.firstMatch
        wait(knob, "the \(name) switch")
        let before = knob.value as? String
        let flipped = NSPredicate { _, _ in (knob.value as? String) != before }
        for _ in 0..<3 where (knob.value as? String) == before {
            tap(knob, "the \(name) switch")
            // 10 s a try: 5 s was short on a runner three times slower than a Mac.
            if XCTWaiter().wait(for: [XCTNSPredicateExpectation(predicate: flipped, object: nil)], timeout: 10) == .completed { break }
        }
        let end = Date().addingTimeInterval(1)
        repeat {
            if (knob.value as? String) == before { return XCTFail("the \(name) switch does not stay flipped: it reads \(knob.value ?? "nothing")") }
            Thread.sleep(forTimeInterval: 0.2)
        } while Date() < end
    }
    /// Pick a choice in a menu, then wait for the menu to close: a tap on a closing menu is lost (#339). A wait, not a
    /// sleep: a sleep is too long on a Mac and too short on some runner.
    private func pick(_ choice: XCUIElement, _ what: String) {
        tap(choice, what)
        if !choice.waitForNonExistence(timeout: 15) { XCTFail("the menu stays open after: \(what)") }
    }
    /// Stop the blinds while they move: Stop (or Stop All) takes the bar's place, and goes again once they are there.
    /// A short demo move can be over before the app's next ask (1.2 s apart while nothing moves) sees it, above all on a
    /// slow CI runner (#335): then Stop never shows, and the bar's own buttons are back instead.
    private func stopIfMoving() {
        let stop = button(startingWith: "Stop")
        if stop.waitForExistence(timeout: 10) {
            // Read it once: Stop can go between two looks (the move ended), and a look at a button that is gone fails
            // the test. Tap where it was, if it was still there to tap.
            if let shot = try? stop.snapshot(), shot.isEnabled, !shot.frame.isEmpty {
                app.coordinate(withNormalizedOffset: .zero).withOffset(CGVector(dx: shot.frame.midX, dy: shot.frame.midY)).tap()
            }
        } else {
            XCTAssertTrue(button(startingWith: "Close").exists || button(startingWith: "Open").exists, "Stop shows while the blinds move, or the move is already over")
        }
    }
    private func hold(_ e: XCUIElement, _ what: String) { wait(e, what); e.press(forDuration: 1.2) }
    /// Empty a text field and type into it.
    private func retype(_ field: XCUIElement, _ text: String, _ what: String) {
        wait(field, what)
        field.tap()
        // The first keyboard on a new simulator can take a minute on a slow CI runner: a look at the field before it
        // is up timed out (#336).
        if !app.keyboards.firstMatch.waitForExistence(timeout: 90) { XCTFail("no keyboard for \(what)") }
        field.coordinate(withNormalizedOffset: CGVector(dx: 0.97, dy: 0.5)).tap()        // the cursor at the end
        for _ in 0..<2 {
            let old = (field.value as? String) ?? ""
            field.typeText(String(repeating: XCUIKeyboardKey.delete.rawValue, count: old.count + 2) + text)
            if (field.value as? String) == text.trimmingCharacters(in: .newlines) || text.hasSuffix("\n") { return }
        }
        XCTFail("\(what) reads \(field.value ?? "nothing"), not \(text)")
    }

    func testARoomAndOneBlind() {
        launch()
        tap(app.staticTexts["Living Room (Demo)"].firstMatch, "the room's card")
        tap(button(startingWith: "Left,"), "the Left blind's card on the room's page")
        tap(button("Close Down"), "Close Down in the blind's drawer")
        wait(text("Closed, slats down"), "the blind closed down", timeout: 25)
        tap(button("Open"), "Open in the drawer")
        let slider = app.sliders.firstMatch
        wait(slider, "the drawer's slider")
        slider.adjust(toNormalizedSliderPosition: 0.8)
        wait(text("60% toward up"), "the blind sent to the slider's tilt", timeout: 25)
        app.swipeDown(velocity: .fast)
        // the room's bar: hold Close All for its choices, then pick a tilt
        hold(button("Close All"), "Close All on the room's page")
        pick(button("Set Tilt…"), "Set Tilt in the hold menu")
        wait(button("Move"), "the position sheet")
        app.sliders.firstMatch.adjust(toNormalizedSliderPosition: 0.25)
        tap(button("Move"), "Move in the position sheet")
        tap(button("Close All"), "Close All")
        stopIfMoving()
    }

    func testEveryRoomFromTheHomePage() {
        launch()
        tap(button("Close All"), "Close All on the home page")
        stopIfMoving()
        hold(button("Open All"), "Open All, held")
        pick(button("Over 10 Minutes"), "a gentle open")
        // one room's own bar on its card
        hold(button("Close"), "the card's Close, held")
        pick(button("Set Tilt…"), "Set Tilt in the card's hold menu")
        tap(button("Move"), "Move")
    }

    func testASchedule() {
        launch()
        app.tabBars.buttons["Automations"].tap()
        tap(button("Run now"), "run the demo's Schedule now")
        tap(button("New Schedule"), "New Schedule")
        // ADR 0007: new Schedules are Light triggers only
        wait(text("Runs when the controller's solar panel"), "a Light trigger is the first choice")
        tap(button(startingWith: "Starts"), "the Starts picker")
        pick(button("When it gets dark"), "when it gets dark")
        tap(button(startingWith: "Exactly then, Increment"), "a few minutes later")
        wait(button(startingWith: "5 min after"), "the Stepper on 5 min after")      // ScheduleEditing.offsetText
        let monday = button("M")
        reach(monday, "Monday")
        let onMondays = monday.isSelected
        tap(monday, "not on Mondays")
        XCTAssertTrue(monday.wait(for: \.isSelected, toEqual: !onMondays, timeout: 15), "Monday changes when tapped")
        tap(button(startingWith: "Tilt"), "the Tilt picker")
        pick(button("Other"), "a tilt of my own")
        wait(app.sliders.firstMatch, "the tilt slider")
        app.sliders.firstMatch.adjust(toNormalizedSliderPosition: 0.75)
        flip("All Blinds")
        // every blind starts picked: a tap takes Middle off, and its check (Selected) goes
        let middle = button("Middle")
        reach(middle, "the Middle blind")
        let picked = middle.isSelected
        tap(middle, "the Middle blind")
        XCTAssertTrue(middle.wait(for: \.isSelected, toEqual: !picked, timeout: 15), "the Middle blind changes when tapped")
        tap(button("Save"), "Save")
        // edit it, then delete it
        let mine = app.buttons.matching(NSPredicate(format: "label CONTAINS 'min after'")).firstMatch
        tap(mine, "the new schedule")
        wait(app.navigationBars["Schedule"], "the schedule, to edit")
        tap(button(startingWith: "Starts"), "the Starts picker")
        pick(button("When it gets light"), "when it gets light")
        tap(button(startingWith: "Gently, over"), "the gentle picker")
        pick(button("10 min"), "over 10 minutes")
        tap(button("Save"), "Save")
        tap(mine, "the schedule again")
        tap(button("Delete Schedule"), "Delete Schedule")
        XCTAssertTrue(mine.waitForNonExistence(timeout: 15), "the schedule is gone")
    }

    /// Save the Scene editor once it can be saved, and wait for it to close.
    private func save() {
        let save = app.navigationBars["Scene"].buttons["Save"]
        wait(save, "the Scene editor's Save")
        XCTAssertTrue(save.wait(for: \.isEnabled, toEqual: true, timeout: 30), "Save can be tapped")
        save.tap()
        XCTAssertTrue(app.navigationBars["Scene"].waitForNonExistence(timeout: 30), "the Scene editor closes once saved")
    }

    func testAScene() {
        launch()
        tap(button("New Scene"), "New Scene under the rooms")
        retype(app.textFields["Name"].firstMatch, "Evening", "the Scene's name")
        flip("Left")
        save()
        tap(button("Evening"), "run the new Scene")
        hold(button("Evening"), "the new Scene, held")
        pick(button("Edit"), "Edit in the hold menu")
        retype(app.textFields["Name"].firstMatch, "Evening Glow", "the name to change")
        save()
        hold(button("Evening Glow"), "the renamed Scene, held")
        pick(button("Delete"), "Delete in the hold menu")
        XCTAssertTrue(button("Evening Glow").waitForNonExistence(timeout: 15), "the Scene is gone")
    }

    func testSettings() {
        launch()
        app.tabBars.buttons["Settings"].tap()
        retype(app.textFields["Name"].firstMatch, "Sam\n", "the display name")
        tap(button(startingWith: "Appearance"), "the Appearance picker")
        pick(button("Dark"), "dark mode")
        wait(button(startingWith: "Appearance, Dark"), "the Appearance picker on Dark")
        flip("Developer Mode")
        wait(app.switches["Beta Firmware"].firstMatch, "the developer's choices")
        // the controller's settings, then one blind's
        tap(button(startingWith: "Living Room (Demo)"), "the demo room in Settings")
        tap(button(startingWith: "Developer"), "the controller's Developer page")
        wait(app.navigationBars.buttons.element(boundBy: 0), "the Developer page")
        app.navigationBars.buttons.element(boundBy: 0).tap()
        tap(button(startingWith: "Left"), "the Left blind's settings")
        retype(app.textFields.firstMatch, "Left2\n", "the blind's name")
        app.navigationBars.buttons.element(boundBy: 0).tap()
        wait(button(startingWith: "Left2"), "the blind renamed")
    }

    func testSetupOnADemoBlind() {
        launch("-wizarddemo")
        for step in ["Save Closed Up", "Save Open", "Save Closed Down"] { tap(button(step), step) }
        wait(text("Left is ready"), "the blind is ready", timeout: 30)
        tap(button("Close Up"), "try Close Up")
        tap(button("Redo Setup"), "Redo Setup")
        tap(button("Save Closed Up"), "the first step again")
        tap(button("Back"), "Back a step")
    }
}
