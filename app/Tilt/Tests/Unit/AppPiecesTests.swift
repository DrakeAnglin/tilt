// The rest of the app's state code: which request to join is shown next (Tilt/TiltApp.swift), Siri and Shortcuts
// (Tilt/Intents.swift), and Apple Home's accessories (Tilt/HomeSetup.swift, AppleHomes).
import CryptoKit
import HomeKit
import XCTest
@testable import Tilt

@MainActor
final class JoinQueueTests: XCTestCase {
    private let c = Controller(record: ControllerRecord(id: "c1", name: "Den", host: "10.0.0.9", cid: "me", owner: true),
                               client: ControllerClient(transport: FakeTransport()), hub: HubWatch(client: { _ in nil }))
    private func ask(_ cid: String) -> JoinAsk { JoinAsk(controller: c, phone: PhoneKey(cid: cid, name: "Pat", owner: 0, me: 0, wait: 1, code: "1234")) }

    func testTheFirstRequestNotShownYetIsShownOnce() {
        var shown: Set<String> = []
        XCTAssertEqual(JoinAsk.next(showing: nil, pending: [ask("a"), ask("b")], shown: &shown, ready: true)?.id, "a")
        XCTAssertEqual(shown, ["a"])
        XCTAssertEqual(JoinAsk.next(showing: nil, pending: [ask("a"), ask("b")], shown: &shown, ready: true)?.id, "b", "a was swiped away")
        XCTAssertNil(JoinAsk.next(showing: nil, pending: [ask("a"), ask("b")], shown: &shown, ready: true))
    }
    func testTheOneOnScreenStaysWhileItIsOpen() {
        var shown: Set<String> = ["a"]
        XCTAssertEqual(JoinAsk.next(showing: ask("a"), pending: [ask("b"), ask("a")], shown: &shown, ready: true)?.id, "a")
        XCTAssertEqual(JoinAsk.next(showing: ask("a"), pending: [ask("b")], shown: &shown, ready: true)?.id, "b", "answered: the next")
    }
    func testNothingIsShownWhileSomethingElseIsInFront() {
        var shown: Set<String> = []
        XCTAssertNil(JoinAsk.next(showing: nil, pending: [ask("a")], shown: &shown, ready: false))
        XCTAssertNil(JoinAsk.next(showing: ask("x"), pending: [ask("a")], shown: &shown, ready: false), "the one shown was answered")
        XCTAssertTrue(shown.isEmpty)
    }
}

@MainActor
final class IntentTests: XCTestCase {
    override func setUp() {
        Launch.current.startFresh()
        Keychain.save(Demo.id, Data(repeating: 7, count: 32))
    }
    override func tearDown() { TiltActions.publish([]); Scenes.save([]) }
    private func demoRoom() { TiltActions.publish([ControllerRecord(id: Demo.id, name: "Demo", host: Demo.host, cid: "demo", owner: true)]) }

    func testSettingTheBlindsMovesEachOne() async throws {
        demoRoom()
        let i = SetBlindsIntent()
        i.percent = 70
        _ = try await i.perform()
        let s = try await ControllerClient(transport: Demo.shared).state()
        let want = Double(TiltMath.tilt(percentOpen: 70, closeUp: s.closeUp == 1))
        XCTAssertTrue(s.b.filter(\.ready).allSatisfy { $0.tgt == want }, "every blind that is set up goes there")
    }
    func testSettingTheBlindsWithNoneReachedSaysSo() async {
        TiltActions.publish([])
        let i = SetBlindsIntent()
        i.percent = 50
        await XCTAssertThrowsAsync(try await i.perform(), "Tilt could not reach your blinds. Is this iPhone on your home Wi-Fi?")
    }
    func testScenesAreOfferedAndRun() async throws {
        demoRoom()
        let sc = BlindScene(name: "Movie", tilts: [BlindTarget(controller: Demo.id, blind: 0): 50])
        Scenes.save([sc])
        let q = SceneQuery()
        let all = try await q.suggestedEntities()
        XCTAssertEqual(all.map(\.name), ["Movie"])
        let some = try await q.entities(for: [sc.id, UUID()])
        XCTAssertEqual(some.map(\.id), [sc.id])
        XCTAssertEqual(String(localized: all[0].displayRepresentation.title), "Movie")
        let run = RunSceneIntent()
        run.scene = all[0]
        _ = try await run.perform()
        TiltActions.publish([])
        await XCTAssertThrowsAsync(try await run.perform(), "Tilt could not reach your blinds. Is this iPhone on your home Wi-Fi?")
        Scenes.save([])
        await XCTAssertThrowsAsync(try await run.perform(), "That scene no longer exists.")
    }
    func testTheShortcutsAreThree() {
        XCTAssertEqual(TiltShortcuts.appShortcuts.count, 3)
    }
}

/// Apple Home in place of HMHomeManager.
final class FakeHomes: HomeManaging {
    weak var delegate: (any HMHomeManagerDelegate)?
    var authorizationStatus: HMHomeManagerAuthorizationStatus = [.determined, .authorized]
    var matterNodeIDs: [UInt64] = [7, 9]
}

@MainActor
final class AppleHomesTests: XCTestCase {
    func testNoAnswerUntilAppleHomeHasListedItsHomes() async {
        let fake = FakeHomes()
        let homes = AppleHomes(make: { fake })
        XCTAssertNil(homes.nodeIDs, "not started")
        await homes.ready()                             // not started: returns at once
        homes.start(); homes.start()
        XCTAssertTrue(fake.delegate === homes)
        XCTAssertNil(homes.nodeIDs, "no answer yet")
        homes.homesUpdated()
        await homes.ready()
        XCTAssertEqual(homes.nodeIDs, [7, 9])
    }
    func testWithNoHomeAccessThereAreNoHomesToWaitFor() async {
        let fake = FakeHomes()
        fake.authorizationStatus = [.determined]
        let homes = AppleHomes(make: { fake })
        homes.start()
        homes.accessChanged([])                         // not answered yet: still waiting
        homes.accessChanged([.determined, .authorized]) // allowed: wait for the homes
        let start = Date()
        await homes.ready()
        XCTAssertGreaterThan(Date().timeIntervalSince(start), 2, "waited for an answer that did not come")
        homes.accessChanged([.determined])
        XCTAssertNil(homes.nodeIDs, "no access, no IDs")
    }
}
