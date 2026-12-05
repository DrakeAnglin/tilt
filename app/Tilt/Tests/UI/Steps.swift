// The steps the UI tests share. Each one looks first, acts, and checks that the act took: on a slow CI runner a tap or
// a hold is sometimes lost, and a step that tries again (and still checks the result) hides nothing (#336).
// So a test file acts on the screen only through a step from here (#388), never by itself: no tap() with nothing in
// it, tap(withNumberOfTaps:), doubleTap(), twoFingerTap(), swipe…(), press(), adjust(), typeText(), pinch(), rotate(),
// coordinate(), click(), doubleClick(), rightClick(), typeKey(), hover() or scroll(), and no extension XCUI… of its own
// (private or not). UITestSteps in tools/test_tools.py checks it (#390). A line kept
// bare on purpose says why in its comment: // bare on purpose: <why>, and is listed in that test.
import XCTest

extension XCUIApplication {
    /// Some text on screen that starts with these words.
    func text(_ words: String) -> XCUIElement { staticTexts.matching(NSPredicate(format: "label BEGINSWITH %@", words)).firstMatch }
    func button(_ label: String) -> XCUIElement { buttons[label].firstMatch }
    /// A button whose label starts with these words ("Left, Open" is the Left blind's card, "Starts, At sunrise" a picker).
    func button(startingWith words: String) -> XCUIElement { buttons.matching(NSPredicate(format: "label BEGINSWITH %@", words)).firstMatch }

    /// The buttons on screen, for a failure's first line: the test log keeps only that line.
    private var shown: String { buttons.allElementsBoundByIndex.map(\.label).filter { !$0.isEmpty }.joined(separator: " | ") }
    /// A try after the first one: in the log, so it shows how often a tap or hold is lost, without failing the run.
    private func again(_ what: String) {
        print("second try: \(what)")
        XCTContext.runActivity(named: "second try: \(what)") { _ in }
    }
    /// Whether this holds within the time: a wait, never a sleep.
    private func soon(_ timeout: TimeInterval, _ holds: @escaping () -> Bool) -> Bool {
        XCTWaiter().wait(for: [XCTNSPredicateExpectation(predicate: NSPredicate { _, _ in holds() }, object: nil)], timeout: timeout) == .completed
    }
    private func onScreen(_ e: XCUIElement) -> Bool { e.exists && e.isHittable }

    /// Long waits: the CI runner is about three times slower than a Mac (#335).
    func wait(_ e: XCUIElement, _ what: String, timeout: TimeInterval = 30) {
        if !e.waitForExistence(timeout: timeout) { XCTFail("not on screen: \(what); buttons: \(shown)\n\(debugDescription)") }
    }
    /// Scroll down to it when it is below the fold (a Form makes its rows only once they are near the screen).
    func reach(_ e: XCUIElement, _ what: String) {
        if !e.waitForExistence(timeout: 8) || !e.isHittable {
            for _ in 0..<6 where !onScreen(e) { swipeUp(velocity: .slow); _ = e.waitForExistence(timeout: 1) }
        }
        wait(e, what)
    }
    /// Tap it, scrolling down to it first when it is below the fold.
    func tap(_ e: XCUIElement, _ what: String) {
        reach(e, what)
        // A button can be on screen before it can be pressed (a setup step waits for the reading to hold still): a tap
        // then does nothing. On a slow CI runner that is often (#335).
        if !e.isEnabled && !e.wait(for: \.isEnabled, toEqual: true, timeout: 30) { XCTFail("\(what) can never be pressed") }
        // A tap on a list that still moves (after a swipe) is lost (#358): wait until it reads the same place twice.
        _ = soon(10) {
            let first = (try? e.snapshot())?.frame
            Thread.sleep(forTimeInterval: 0.2)
            return first != nil && first == (try? e.snapshot())?.frame
        }
        e.tap()
    }
    /// Tap it until `next` shows: a lost tap is tried again while it is still on screen, 3 tries. 30 s a try: a tap
    /// that is only slow must show before a second one goes (a back button tapped twice goes back two pages).
    func tap(_ e: XCUIElement, _ what: String, shows next: XCUIElement, timeout: TimeInterval = 30) {
        tap(e, what, until: { next.exists }, timeout: timeout, else: "nothing new after: \(what)")
    }
    /// Tap it until `gone` is gone. A second tap only while `e` is still on screen, so it never does a thing twice.
    func tap(_ e: XCUIElement, _ what: String, closes gone: XCUIElement, timeout: TimeInterval = 30) {
        tap(e, what, until: { !gone.exists }, timeout: timeout, else: "still open after: \(what)")
    }
    private func tap(_ e: XCUIElement, _ what: String, until took: @escaping () -> Bool, timeout: TimeInterval, else failure: String) {
        for n in 0..<3 {
            if n > 0 {
                if took() { return }
                guard onScreen(e) else { break }
                again(what)
            }
            tap(e, what)
            if soon(timeout, took) { return }
        }
        if !soon(timeout, took) { XCTFail("\(failure); buttons: \(shown)") }
    }

    /// Open a tab: tap its button until it reads selected, 3 tries (#356).
    func tab(_ name: String) {
        let b = tabBars.buttons[name]
        wait(b, "the \(name) tab")
        for n in 0..<3 where !b.isSelected {
            if n > 0 { again("the \(name) tab") }
            b.tap()
            if b.wait(for: \.isSelected, toEqual: true, timeout: 10) { return }
        }
        if !b.isSelected { XCTFail("the \(name) tab never opened; buttons: \(shown)") }
    }

    /// Flip a switch (its own knob: a tap on the row's label does not flip it), and once more if the tap was lost.
    /// It looks before every tap: on a slow CI runner a tap can show after the wait, and a second tap would flip the
    /// switch back (#339). Then it checks that the switch stays flipped for a second; one that went back (a late tap on
    /// a slow runner, seen on CI in #336's pull request) is looked at and flipped again, 3 tries in all.
    func flip(_ name: String) {
        let knob = switches[name].firstMatch.switches.firstMatch
        wait(knob, "the \(name) switch")
        let before = knob.value as? String
        var wentBack = false
        for n in 0..<3 {
            if (knob.value as? String) == before {
                if n > 0 { again("the \(name) switch") }
                tap(knob, "the \(name) switch")
                // 30 s a try: a tap that is only slow must show before the next one goes, or the two undo each
                // other (10 s was short on CI: "does not stay flipped" in #336's pull request).
                if !soon(30, { (knob.value as? String) != before }) { continue }
            }
            // Stays flipped: it does not go back within a second (a look every 0.2 s).
            let end = Date().addingTimeInterval(1)
            while Date() < end && (knob.value as? String) != before { Thread.sleep(forTimeInterval: 0.2) }
            if (knob.value as? String) != before { return }
            wentBack = true
        }
        XCTFail("the \(name) switch \(wentBack ? "does not stay flipped" : "never flipped"): it reads \(knob.value ?? "nothing")")
    }
    /// Pick a choice in a menu, then wait for the menu to close: a tap on a closing menu is lost (#339). A wait, not a
    /// sleep: a sleep is too long on a Mac and too short on some runner.
    func pick(_ choice: XCUIElement, _ what: String) {
        tap(choice, what)
        if !choice.waitForNonExistence(timeout: 15) { XCTFail("the menu stays open after: \(what)") }
    }
    /// Hold it until its menu opens, showing `choice`. On the runner a hold sometimes arrives as a plain tap, which runs
    /// the button's own action (Close All, the Scene) and opens no menu (#340): look, hold again, 3 tries. A lost hold
    /// on Close All starts a move, and Stop takes the bar's place until it ends, so each try waits for it to be back.
    func hold(_ e: XCUIElement, _ what: String, opens choice: XCUIElement) {
        // 5 tries, each hold longer than the one before, each on a button that has stopped moving: on the runner three
        // 2 s holds all came as taps once, with the button on screen (#355).
        let pressable = NSPredicate(format: "exists == true AND hittable == true")
        for n in 0..<5 {
            if choice.exists { return }
            if n > 0 { again(what) }
            wait(e, what)
            // Not pressable after a minute: something covers it (a drawer that did not close, #388). A press there
            // lands on what covers it and runs that button's action, so fail now, naming the cause.
            if XCTWaiter().wait(for: [XCTNSPredicateExpectation(predicate: pressable, object: e)], timeout: 60) != .completed {
                if choice.exists { return }     // a late menu from the last try opened over it: the hold took
                XCTFail("\(what) is covered or off screen; buttons: \(shown)")
                return
            }
            _ = soon(10) {
                let first = (try? e.snapshot())?.frame
                Thread.sleep(forTimeInterval: 0.2)
                return first != nil && first == (try? e.snapshot())?.frame
            }
            e.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).press(forDuration: 2 + Double(n))
            if choice.waitForExistence(timeout: 10) { return }
        }
        XCTFail("the hold menu never opened: \(what); buttons: \(shown)")
    }
    /// Stop the blinds while they move: Stop (or Stop All) takes the bar's place, and goes again once they are there.
    /// A short demo move can be over before the app's next ask (1.2 s apart while nothing moves) sees it, above all on a
    /// slow CI runner (#335): then Stop never shows, and the bar's own buttons are back instead.
    func stopIfMoving() {
        let stop = button(startingWith: "Stop")
        if stop.waitForExistence(timeout: 10) {
            // Read it once: Stop can go between two looks (the move ended), and a look at a button that is gone fails
            // the test. Tap where it was, if it was still there to tap.
            if let shot = try? stop.snapshot(), shot.isEnabled, !shot.frame.isEmpty {
                coordinate(withNormalizedOffset: .zero).withOffset(CGVector(dx: shot.frame.midX, dy: shot.frame.midY)).tap()
            }
        } else {
            XCTAssertTrue(button(startingWith: "Close").exists || button(startingWith: "Open").exists, "Stop shows while the blinds move, or the move is already over")
        }
    }
    /// Close the blind's drawer: drag its grab bar to the bottom of the screen, until the grab bar is gone, 3 tries.
    /// Never a swipe from the screen's center: that lands on the drawer's picture, which has a drag of its own, and
    /// then the picture moves the blind and the drawer stays (#388).
    func closeDrawer(_ what: String) {
        let grabber = buttons["Sheet Grabber"].firstMatch
        wait(grabber, "the grab bar of \(what)")
        for n in 0..<3 {
            if n > 0 {
                if !grabber.exists { return }
                again(what)
            }
            grabber.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5))
                .press(forDuration: 0.1, thenDragTo: coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.99)), withVelocity: .fast, thenHoldForDuration: 0)
            if grabber.waitForNonExistence(timeout: 10) { return }
        }
        XCTFail("the drawer never closed: \(what); buttons: \(shown)")
    }
    /// Move a slider to a place (0 to 1), and again if it is not there, 3 tries. Sliding twice to the same place does
    /// nothing twice. The goal must be away from where the slider starts: one it already reads would pass a lost
    /// slide unseen (#389's review).
    func slide(_ slider: XCUIElement, to goal: CGFloat, _ what: String) {
        wait(slider, what)
        let there = { abs(slider.normalizedSliderPosition - goal) <= 0.1 }
        if there() {
            XCTFail("\(what) already reads \(slider.normalizedSliderPosition), near \(goal): pick a goal it does not read, or the check proves nothing")
            return
        }
        for n in 0..<3 {
            if n > 0 {
                if there() { return }
                again(what)
            }
            slider.adjust(toNormalizedSliderPosition: goal)
            if soon(10, there) { return }
        }
        XCTFail("\(what) reads \(slider.normalizedSliderPosition), not \(goal)")
    }
    /// Empty a text field and type into it.
    func retype(_ field: XCUIElement, _ text: String, _ what: String) {
        wait(field, what)
        // A tap on the field that is lost brings no keyboard: tap again while none is up, 3 tries (#388). The first
        // keyboard on a new simulator can take a minute on a slow CI runner: a look at the field before it is up
        // timed out (#336), so the last word is a 90 s wait.
        let keyboard = keyboards.firstMatch
        for n in 0..<3 {
            if n > 0 {
                if keyboard.exists { break }
                again(what)
            }
            field.tap()
            if keyboard.waitForExistence(timeout: 30) { break }
        }
        if !keyboard.waitForExistence(timeout: 90) { XCTFail("no keyboard for \(what)") }
        // The field's value can lag behind what was typed on a slow runner: a short read left letters of the old name
        // in front ("EEvening Glow", #355). So each try puts the cursor at the end, deletes more than any name here,
        // and waits for the value to read right before it tries again.
        let want = text.trimmingCharacters(in: .newlines)
        for _ in 0..<3 {
            field.coordinate(withNormalizedOffset: CGVector(dx: 0.97, dy: 0.5)).tap()    // the cursor at the end
            let old = (field.value as? String) ?? ""
            field.typeText(String(repeating: XCUIKeyboardKey.delete.rawValue, count: max(old.count, 60) + 2) + text)
            if text.hasSuffix("\n") { return }
            // A new expectation for each wait: one is waited on only once.
            let right = XCTNSPredicateExpectation(predicate: NSPredicate(format: "value == %@", want), object: field)
            if XCTWaiter().wait(for: [right], timeout: 5) == .completed { return }
        }
        XCTFail("\(what) reads \(field.value ?? "nothing"), not \(text)")
    }
}
