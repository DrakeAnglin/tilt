// Scenes and Schedules (Tilt/Automations.swift): the Scene store, the page's rules, the editors, the location.
import CoreLocation
import SwiftUI
import XCTest
@testable import Tilt

@MainActor
final class SceneStoreTests: XCTestCase {
    override func setUp() { Launch.current.startFresh() }

    func testLoadReadsTheScenesTheControllersKeep() async {
        let c = await Fixture.controller()
        let store = SceneStore()
        await store.load([c])
        XCTAssertEqual(Set(store.scenes.map(\.name)), ["Morning", "Movie"], "the demo room keeps two")
        XCTAssertEqual(Scenes.load().count, 2, "a copy is kept on the phone")
    }
    /// A board with Port 1 only (#386): the editors offer Port 1 only, and a Scene saved there never holds a missing Port.
    func testAOnePortBoardOffersAndSavesOnlyItsPort() async throws {
        let t = Recorder()
        await t.answer(Api.state, #"{"v":"2.3.1","name":"Den","batt":{"v":3.9,"pct":80,"st":"battery","low":0},"closeUp":1,"sync":0,"mv":-1,"b":[{"name":"A","hid":0,"pres":1,"seen":1,"cal":1,"tilt":0,"tgt":0,"mov":0,"q":0,"fav":0,"ang":0,"last":"ok"},{"name":"Blind 2","hid":0,"pres":0,"seen":1,"cal":0,"mov":0,"q":0,"fav":0,"last":"","there":0},{"name":"Blind 3","hid":0,"pres":0,"seen":1,"cal":0,"mov":0,"q":0,"fav":0,"last":"","there":0}]}"#)
        let c = await Fixture.controller(t)
        XCTAssertEqual(c.state?.pickBlinds.map(\.port), [0], "the Schedule and Scene editors offer Port 1 only")
        XCTAssertEqual(c.state?.portLimits.there, 1)
        let store = SceneStore()
        await store.load([c])
        let s = BlindScene(name: "Sawn", tilts: [BlindTarget(controller: c.id, blind: 0): 30, BlindTarget(controller: c.id, blind: 2): -50], gid: 0)
        try await store.save(s, controllers: [c])
        let saved = try XCTUnwrap(store.scenes.first { $0.id == s.id })
        XCTAssertEqual(saved.tilts, [BlindTarget(controller: c.id, blind: 0): 30], "Port 3 is not on this board: left out")
        let writes = await t.sent("/api/scene")
        XCTAssertEqual(writes.count, 1)
        XCTAssertTrue(writes[0].contains("mask=1&"), "only Port 1's bit is written (got \(writes[0]))")
    }
    func testASecondLoadSoonAfterIsSkipped() async {
        let t = Recorder(), c = await Fixture.controller(t)
        let store = SceneStore()
        await store.load([c])
        await store.load([c], soon: true)
        let reads = await t.sent(Api.scenes).count
        XCTAssertEqual(reads, 1)
    }
    func testSavingANewSceneWritesItToItsControllerAndKeepsIt() async throws {
        let t = Recorder(), c = await Fixture.controller(t)
        let store = SceneStore()
        await store.load([c])
        var s = BlindScene(name: "  Reading  ", tilts: [BlindTarget(controller: c.id, blind: 0): 40, BlindTarget(controller: "gone", blind: 0): 10], gid: 0)
        s.symbol = "book"
        try await store.save(s, controllers: [c])
        let saved = try XCTUnwrap(store.scenes.first { $0.id == s.id })
        XCTAssertNotEqual(saved.gid, 0, "a Scene gets an id the controllers know it by")
        XCTAssertEqual(saved.tilts, [BlindTarget(controller: c.id, blind: 0): 40], "a controller not on this phone is left out")
        XCTAssertTrue(saved.seen)
        let writes = await t.sent("/api/scene")
        XCTAssertEqual(writes.count, 1)
        await store.load([c])
        XCTAssertTrue(store.scenes.contains { $0.gid == saved.gid }, "read back from the controller")
    }
    func testAnEmptyNameSavesAsScene() async throws {
        let c = await Fixture.controller()
        let store = SceneStore()
        await store.load([c])
        try await store.save(BlindScene(name: "   ", tilts: [BlindTarget(controller: c.id, blind: 1): 0]), controllers: [c])
        XCTAssertTrue(store.scenes.contains { $0.name == "Scene" })
    }
    func testEditingASceneReplacesIt() async throws {
        let c = await Fixture.controller()
        let store = SceneStore()
        await store.load([c])
        var s = try XCTUnwrap(store.scenes.first { $0.name == "Movie" })
        s.name = "Film"
        try await store.save(s, controllers: [c])
        XCTAssertEqual(store.scenes.filter { $0.id == s.id }.map(\.name), ["Film"])
        XCTAssertEqual(store.scenes.count, 2)
    }
    func testDeletingASceneTakesItOffTheControllerAndThePhone() async throws {
        let c = await Fixture.controller()
        let store = SceneStore()
        await store.load([c])
        let s = try XCTUnwrap(store.scenes.first { $0.name == "Movie" })
        try await store.save(s, delete: true, controllers: [c])
        XCTAssertFalse(store.scenes.contains { $0.id == s.id })
        await store.load([c])
        XCTAssertFalse(store.scenes.contains { $0.name == "Movie" }, "gone from the controller too")
    }
    func testAWriteThatFailsReadsAgainAndSaysWhy() async throws {
        let t = Recorder(), c = await Fixture.controller(t)
        let store = SceneStore()
        await store.load([c])
        await t.refuse("/api/scene", "The controller is busy.")
        do {
            try await store.save(BlindScene(name: "X", tilts: [BlindTarget(controller: c.id, blind: 0): 0]), controllers: [c])
            XCTFail("it should throw")
        } catch { XCTAssertEqual(error.localizedDescription, "The controller is busy.") }
        let reads = await t.sent(Api.scenes).count
        XCTAssertEqual(reads, 2, "read again after the failed write")
        XCTAssertFalse(store.scenes.contains { $0.name == "X" })
    }
    func testAControllerThatDidNotAnswerIsAskedAgainBeforeASave() async throws {
        let t = Recorder(), c = await Fixture.controller(t)
        let store = SceneStore()
        await t.refuse(Api.scenes)
        await store.load([c])
        await t.allow(Api.scenes)
        try await store.save(BlindScene(name: "Late", tilts: [BlindTarget(controller: c.id, blind: 0): 0]), controllers: [c])
        let reads = await t.sent(Api.scenes).count
        XCTAssertEqual(reads, 2)
        XCTAssertTrue(store.scenes.contains { $0.name == "Late" && $0.seen })
    }
    func testFirmwareWithoutScenesKeepsThePartOnThePhone() async throws {
        let t = Recorder(), c = await Fixture.controller(t)
        await t.answer(Api.scenes, #"{"ok":0,"err":"unknown command"}"#, #"{"ok":0,"err":"unknown command"}"#)
        let store = SceneStore()
        store.scenes = []
        await store.load([c])
        try await store.save(BlindScene(name: "Here", tilts: [BlindTarget(controller: c.id, blind: 0): 0]), controllers: [c])
        let s = try XCTUnwrap(store.scenes.first { $0.name == "Here" })
        XCTAssertFalse(s.seen, "it is not on the controller")
    }
    func testAPhoneOnlySceneGoesOntoTheControllersOnceTheyAnswer() async {
        let t = Recorder(), c = await Fixture.controller(t)
        let store = SceneStore()
        store.scenes = [BlindScene(name: "Old", tilts: [BlindTarget(controller: c.id, blind: 0): 20], seen: false)]
        store.save()
        await store.load([c])
        let writes = await t.sent("/api/scene").count
        XCTAssertEqual(writes, 1)
        XCTAssertTrue(store.scenes.contains { $0.name == "Old" && $0.seen })
    }
    func testRunMovesTheBlindsAndNotesAFailure() async {
        let t = Recorder(), c = await Fixture.controller(t)
        let store = SceneStore()
        store.run(BlindScene(name: "Go", tilts: [BlindTarget(controller: c.id, blind: 0): 60]), controllers: [c])
        await eventually("the blind was sent") { await !t.sent("/api/go").isEmpty }
        await t.refuse("/api/go", "Stuck.")
        store.run(BlindScene(name: "Go", tilts: [BlindTarget(controller: c.id, blind: 0): 10]), controllers: [c])
        await eventually("the reason is kept") { c.lastError == "Stuck." }
    }
    func testPruneDropsScenesThatOnlyMovedARemovedController() {
        let store = SceneStore()
        store.scenes = [BlindScene(name: "A", tilts: [BlindTarget(controller: "a", blind: 0): 0]),
                        BlindScene(name: "B", tilts: [BlindTarget(controller: "b", blind: 0): 0])]
        store.prune(controller: "a")
        XCTAssertEqual(store.scenes.map(\.name), ["B"])
        store.prune(controller: "z")
        XCTAssertEqual(store.scenes.map(\.name), ["B"])
    }
    func testARefreshDuringAWriteThatLeavesTheControllerOutDoesNotCrash() async throws {
        let t = Recorder(), mid = MidWrite(t)
        let c = Controller(record: ControllerRecord(id: "c1", name: "Room", host: "10.0.0.9", cid: "0000000000000001", owner: true),
                           client: ControllerClient(transport: mid))
        c.state = try? await c.client.state()
        let store = SceneStore()
        await store.load([c])
        // during the Scene write, a refresh that cannot read this controller: it drops out of what was read
        await mid.during {
            await t.refuse(Api.scenes)
            await store.load([c])
            await t.allow(Api.scenes)
        }
        try await store.save(BlindScene(name: "Late read", tilts: [BlindTarget(controller: c.id, blind: 0): 30]), controllers: [c])
        XCTAssertTrue(store.scenes.contains { $0.name == "Late read" }, "the Scene is saved")
        await store.load([c])
        XCTAssertTrue(store.scenes.contains { $0.name == "Late read" && $0.seen }, "a later refresh shows it on the controller")
    }
}

/// A transport that runs `work` once, in the middle of the next Scene write (after it was sent, before it answers).
actor MidWrite: ControllerTransport {
    nonisolated let host = "10.0.0.9"
    private let inner: Recorder
    private var work: (@MainActor @Sendable () async -> Void)?
    init(_ inner: Recorder) { self.inner = inner }
    func during(_ w: @escaping @MainActor @Sendable () async -> Void) { work = w }
    func move(to host: String) {}
    func call(_ command: String) async throws -> Data {
        let answer = try await inner.call(command)
        if command.hasPrefix("/api/scene?"), let w = work { work = nil; await w() }
        return answer
    }
}

/// A location source that answers as told.
@MainActor
final class FakeLocation: LocationSource {
    var status: CLAuthorizationStatus
    var answer: CLAuthorizationStatus = .authorizedWhenInUse
    var fix: CLLocationCoordinate2D? = CLLocationCoordinate2D(latitude: 52.1, longitude: 5.1)
    var asked = 0, fixes = 0
    var holdFix = false
    var changed: (() -> Void)?
    var located: ((CLLocationCoordinate2D?) -> Void)?
    init(_ status: CLAuthorizationStatus) { self.status = status }
    func askPermission() { asked += 1; Task { @MainActor in self.changed?(); self.status = self.answer; self.changed?() } }
    func askFix() { fixes += 1; if !holdFix { Task { @MainActor in self.located?(self.fix) } } }
}

@MainActor
final class LocatorTests: XCTestCase {
    func testAllowedGivesOneFix() async {
        let f = FakeLocation(.authorizedWhenInUse)
        let at = await Locator(source: f).once()
        XCTAssertEqual(at?.latitude, 52.1)
        XCTAssertEqual(f.asked, 0)
    }
    func testNotAskedYetWaitsForTheAnswerFirst() async {
        let f = FakeLocation(.notDetermined)
        let at = await Locator(source: f).once()
        XCTAssertEqual(f.asked, 1)
        XCTAssertEqual(at?.longitude, 5.1)
    }
    func testRefusedGivesNothing() async {
        let f = FakeLocation(.notDetermined)
        f.answer = .denied
        let at = await Locator(source: f).once()
        XCTAssertNil(at)
        XCTAssertEqual(f.fixes, 0)
    }
    func testAskingAgainWhileWaitingGivesNothing() async {
        let f = FakeLocation(.authorizedAlways)
        f.holdFix = true
        let l = Locator(source: f)
        let first = Task { await l.once() }
        await eventually("asked for a fix") { f.fixes == 1 }
        let second = await l.once()
        XCTAssertNil(second)
        f.located?(nil)
        let firstAt = await first.value
        XCTAssertNil(firstAt, "no fix came")
    }
    func testTheSystemSourcePassesItsCallbacksOn() async {
        let s = SystemLocation()
        XCTAssertNotNil(s.status as CLAuthorizationStatus?)
        var changes = 0
        var got: [CLLocationCoordinate2D?] = []
        s.changed = { changes += 1 }
        s.located = { got.append($0) }
        let m = CLLocationManager()
        s.locationManagerDidChangeAuthorization(m)
        s.locationManager(m, didUpdateLocations: [CLLocation(latitude: 1, longitude: 2)])
        s.locationManager(m, didFailWithError: URLError(.timedOut))
        await eventually("all three passed on") { changes >= 1 && got.count == 2 }
        XCTAssertEqual(got.first??.latitude, 1)
        XCTAssertNil(got.last!)
    }
}

@MainActor
final class AutomationsPageTests: XCTestCase {
    override func setUp() { Launch.current.startFresh() }

    func testAGuestCannotChangeSchedules() async {
        let guest = await Fixture.controller(owner: false)
        XCTAssertFalse(AutomationsPage(controllers: [guest]).owner, "no New Schedule, no editing, the switch is off limits")
        let owner = await Fixture.controller(Recorder(), id: "c2", owner: true)
        XCTAssertTrue(AutomationsPage(controllers: [guest, owner]).owner, "an Owner of one controller makes Schedules")
        XCTAssertFalse(AutomationsPage(controllers: []).owner)
    }
    func testBlindNames() async {
        let c = await Fixture.controller(name: "Living")
        let page = AutomationsPage(controllers: [c])
        let all = page.allTargets()
        XCTAssertEqual(all.count, 3, "the demo room's three blinds are set up")
        XCTAssertEqual(page.blindNames(Schedule(targets: all)), "All blinds")
        XCTAssertEqual(page.blindNames(Schedule(targets: [BlindTarget(controller: c.id, blind: 2), BlindTarget(controller: c.id, blind: 0)])), "Left, Right")
        XCTAssertEqual(page.blindNames(Schedule(targets: [BlindTarget(controller: "other", blind: 0)])), "No blinds")
    }
    func testLastRunLines() async {
        let a = await Fixture.controller(id: "a", name: "Kitchen"), b = await Fixture.controller(Recorder(), id: "b", name: "Den")
        let page = AutomationsPage(controllers: [a, b])
        var s = Schedule(kind: 4, targets: [BlindTarget(controller: "a", blind: 0)])
        s.lastRun = ["a": LastRun(at: Date(), why: 1)]
        let one = page.lastRunLines(s)
        XCTAssertEqual(one.count, 1)
        XCTAssertFalse(one[0].contains("Living Room"), "one controller: no name")
        s.targets.insert(BlindTarget(controller: "b", blind: 0))
        s.lastRun["b"] = LastRun(at: Date().addingTimeInterval(-3 * 86400), why: 1)
        s.lastRun["x"] = LastRun(at: Date(), why: 1)
        let many = page.lastRunLines(s)
        XCTAssertEqual(many.filter { $0.hasPrefix("Living Room (Demo): ") }.count, 2, "each named as it calls itself")
        XCTAssertTrue(many.contains { $0.hasPrefix("A controller: ") }, "one not on this phone")
        s.kind = 0
        XCTAssertEqual(page.lastRunLines(s), [], "only light Schedules say when they ran")
    }
    func testRunNowMovesEachBlindThatIsSetUp() async {
        let t = Recorder(), c = await Fixture.controller(t)
        let page = AutomationsPage(controllers: [c])
        page.runNow(Schedule(tilt: 40, targets: [BlindTarget(controller: c.id, blind: 1), BlindTarget(controller: c.id, blind: 7), BlindTarget(controller: "x", blind: 0)]))
        await eventually("sent") { await t.sent("/api/go").count == 1 }
        let go = await t.sent("/api/go")
        XCTAssertEqual(go, [Api.go(blind: 1, tilt: 40)])
    }
    func testSetPlaceSendsTheLocationToEveryController() async {
        let t = Recorder(), c = await Fixture.controller(t)
        let page = AutomationsPage(controllers: [c])
        let store = AutomationStore(remember: { _, _ in })
        let problem = await page.setPlace(locator: Locator(source: FakeLocation(.authorizedWhenInUse)), store: store)
        XCTAssertNil(problem)
        let sets = await t.sent("/api/set")
        XCTAssertFalse(sets.isEmpty, "the location went to the controller")
        let none = await page.setPlace(locator: Locator(source: FakeLocation(.denied)), store: store)
        XCTAssertEqual(none, "Tilt could not get this phone's location. Allow location for Tilt in Settings.")
    }
    func testTheEditorsRules() async {
        XCTAssertFalse(ScheduleEditing.isCustom(0)); XCTAssertFalse(ScheduleEditing.isCustom(-100)); XCTAssertTrue(ScheduleEditing.isCustom(35))
        var s = Schedule(tilt: 100)
        XCTAssertTrue(ScheduleEditing.pick(1, into: &s)); XCTAssertEqual(s.tilt, 50)
        XCTAssertFalse(ScheduleEditing.pick(-100, into: &s)); XCTAssertEqual(s.tilt, -100)
        XCTAssertEqual(ScheduleEditing.offsetText(0), "Exactly then")
        XCTAssertEqual(ScheduleEditing.offsetText(15), "15 min after")
        XCTAssertEqual(ScheduleEditing.offsetText(-30), "30 min before")
        let t = BlindTarget(controller: "a", blind: 0)
        ScheduleEditing.flip(t, in: &s); XCTAssertEqual(s.targets, [t])
        ScheduleEditing.flip(t, in: &s); XCTAssertEqual(s.targets, [])
        let every: Set = [t, BlindTarget(controller: "a", blind: 1)]
        XCTAssertEqual(ScheduleEditing.saved(s, all: true, everyBlind: every).targets, every)
        XCTAssertEqual(ScheduleEditing.saved(s, all: false, everyBlind: every).targets, [])
        let c = await Fixture.controller()
        let shown = Set((0..<3).map { BlindTarget(controller: c.id, blind: $0) })
        XCTAssertTrue(ScheduleEditing.startsAll(Schedule(), isNew: true, controllers: [c]))
        XCTAssertTrue(ScheduleEditing.startsAll(Schedule(targets: shown), isNew: false, controllers: [c]))
        XCTAssertFalse(ScheduleEditing.startsAll(Schedule(targets: [BlindTarget(controller: c.id, blind: 0)]), isNew: false, controllers: [c]))
        XCTAssertFalse(ScheduleEditing.canSave(BlindScene(name: "A")), "moves no blind")
        XCTAssertFalse(ScheduleEditing.canSave(BlindScene(name: " ", tilts: [t: 0])), "no name")
        XCTAssertTrue(ScheduleEditing.canSave(BlindScene(name: "A", tilts: [t: 0])))
    }

    // The screens, laid out for an Owner and for a Guest.
    private func model(_ cs: [Controller]) -> AppModel { let m = AppModel(); m.controllers = cs; return m }
    func testTheAutomationsPageLaysOut() async {
        for owner in [true, false] {
            let c = await Fixture.controller(owner: owner)
            await Fixture.render(AutomationsTab().environment(model([c])), settle: 1)
        }
    }
    func testTheEditorsLayOut() async {
        let c = await Fixture.controller()
        let m = model([c])
        let every = Set((0..<3).map { BlindTarget(controller: c.id, blind: $0) })
        await Fixture.render(ScheduleEditor(schedule: Schedule(kind: 0, tilt: 30, targets: [BlindTarget(controller: c.id, blind: 0)]), isNew: false, everyBlind: every, panels: [c.id: 1]) { _, _ in }.environment(m))
        await Fixture.render(ScheduleEditor(schedule: Schedule(kind: 1, offset: 10), isNew: true, everyBlind: every, panels: [:]) { _, _ in }.environment(m))
        await Fixture.render(SceneEditor(scene: BlindScene(name: "Movie", tilts: [BlindTarget(controller: c.id, blind: 0): -100])) { _ in }.environment(m))
    }
}
