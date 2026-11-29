// What the app knows about the Tilt Hub (Tilt/Hub.swift): found, connected, waiting, the new-controller banner, misses
// before Unreachable, asks. A fake hub answers; Pairing is the fake hub's half (FakePairing).
import CryptoKit
import XCTest
@testable import Tilt

@MainActor
final class HubWatchTests: XCTestCase {
    private var hubSide: FakeTransport!
    private var pairing: FakePairing!
    private var nodes: Set<UInt64>?
    private var watch: HubWatch!
    private var log: NoticeLog!
    private let router = HubOffline.router
    private let found = HubWatch.FoundHub(host: "10.0.0.2", id: "h1", owned: false)

    override func setUp() {
        Launch.current.startFresh()
        HubOffline.router = { nil }
        ["hub-h1", HubWatch.recordKey].forEach(Keychain.delete)
        log = NoticeLog()
        hubSide = FakeTransport()
        hubSide.on(HubApi.info, hubInfoAnswer())
        hubSide.on(HubApi.keys, ["ok": 1, "keys": [person("me", owner: 1, me: 1)]])
        pairing = FakePairing()
        nodes = nil
        let side = hubSide!
        watch = HubWatch(send: pairing.send, client: { _ in HubClient(transport: side) }, appleNodes: { [unowned self] in nodes })
    }
    override func tearDown() { HubOffline.router = router; log.restore(); Keychain.delete(HubWatch.recordKey) }

    /// Connected as the hub's owner, as `connect` leaves it.
    private func connectAsOwner(topic: String = "") async throws {
        watch.noteFound(found)
        pairing.owner = 1; pairing.topic = topic; pairing.salt = Data("12345678".utf8)
        try await watch.connect(code: "1234-5678")
    }
    /// Run `change` on the main thread while the hub is still answering (an answer for a record that has gone).
    nonisolated private func meanwhile(_ change: @escaping @MainActor () -> Void) { DispatchQueue.main.sync { MainActor.assumeIsolated(change) } }

    // ---- found
    func testNothingFoundNothingConnected() {
        XCTAssertEqual(watch.status, .none)
        XCTAssertEqual(watch.statusWord, "Not connected")
        XCTAssertNil(watch.host)
        XCTAssertFalse(watch.isOwner)
        XCTAssertThrowsError(try watch.client()) { XCTAssertEqual($0.localizedDescription, "This iPhone is not connected to the Tilt Hub.") }
    }
    func testAFoundHubIsNewOrSomeoneElses() {
        watch.noteFound(found)
        XCTAssertEqual(watch.status, .newHub)
        XCTAssertEqual(watch.host, "10.0.0.2")
        watch.noteFound(.init(host: "10.0.0.2", id: "h1", owned: true))
        XCTAssertEqual(watch.status, .someoneElses)
        watch.noteFound(nil)
        XCTAssertEqual(watch.status, .none)
    }
    func testNotConnectedTheFoundHubIsAskedWhetherItHasAnOwner() async {
        let w = HubWatch(send: { _, path, _ in path == "/hub" ? (200, json(["owned": 1])) : (404, Data()) }, client: { _ in nil }, appleNodes: { nil })
        await w.refresh()
        XCTAssertNil(w.found, "nothing found: nothing asked")
        w.noteFound(found)
        await w.refresh()
        XCTAssertEqual(w.status, .someoneElses)
    }

    // ---- connecting
    func testConnectNeedsAHubAndAnEightDigitCode() async {
        await XCTAssertThrowsAsync(try await self.watch.connect(code: "12345678"), "No Tilt Hub was found on your Wi-Fi.")
        watch.noteFound(found)
        await XCTAssertThrowsAsync(try await self.watch.connect(code: "1234"), "The setup code has 8 digits. It is on the hub's label.")
    }
    func testTheFirstPhoneBecomesTheOwner() async throws {
        hubSide.on(HubApi.info, hubInfoAnswer(topic: "ht"))
        try await connectAsOwner(topic: "ht")
        XCTAssertEqual(pairing.paths, ["/x/pair"])
        XCTAssertEqual(watch.status, .connected)
        XCTAssertTrue(watch.isOwner)
        XCTAssertEqual(watch.statusWord, "Connected")
        XCTAssertEqual(watch.record?.topic, "ht")
        XCTAssertEqual(Keychain.load("hub-h1"), pairing.key.map { $0.withUnsafeBytes { Data($0) } }, "the hub's key is kept")
        XCTAssertEqual(HubWatch.loadRecord(), watch.record, "the record is kept in the Keychain")
        XCTAssertEqual(watch.everyone?.map(\.cid), ["me"])
    }
    func testAWrongCodeIsSaidAndNothingKept() async {
        hubSide.fail(HubApi.info, LinkProblem.notPaired)
        watch.noteFound(found)
        await XCTAssertThrowsAsync(try await self.watch.connect(code: "87654321"), "That setup code is not right. Check the label on the hub and try again.")
        XCTAssertNil(watch.record)
        XCTAssertNil(Keychain.load("hub-h1"))
        XCTAssertNil(HubWatch.loadRecord())
    }
    func testAskingToJoinWaitsForTheOwner() async throws {
        watch.noteFound(.init(host: "10.0.0.2", id: "h1", owned: true))
        pairing.wait = 1; pairing.topic = "ht"
        try await watch.askToJoin()
        XCTAssertEqual(pairing.paths, ["/x/ask"])
        XCTAssertEqual(watch.status, .waiting)
        XCTAssertEqual(watch.statusWord, "Waiting for its owner")
        XCTAssertFalse(watch.isOwner)
        hubSide.fail(HubApi.info, LinkProblem.waiting)
        await watch.refresh()
        XCTAssertEqual(watch.status, .waiting, "still waiting")
        XCTAssertEqual(watch.answering, true)
        hubSide.on(HubApi.info, hubInfoAnswer())
        hubSide.on(HubApi.keys, ["ok": 1, "keys": [person("me", me: 1)]])
        await watch.refresh()
        XCTAssertEqual(watch.status, .connected, "the owner let this iPhone in")
        XCTAssertFalse(watch.isOwner, "as a Guest")
        XCTAssertEqual(watch.asks, [], "a Guest is not shown the requests")
    }
    func testAskingToJoinWithNoHubFoundSaysSo() async {
        await XCTAssertThrowsAsync(try await self.watch.askToJoin(), "No Tilt Hub was found on your Wi-Fi.")
    }

    // ---- the check
    func testACheckReadsWhatTheHubSays() async throws {
        try await connectAsOwner()
        hubSide.on(HubApi.info, hubInfoAnswer(topic: "new-topic", homes: [["node": "1A", "vendor": 4937]], new: [["ble": "aa", "rssi": -60]]))
        hubSide.on(HubApi.keys, ["ok": 1, "keys": [person("me", owner: 1, me: 1), person("p2", wait: 1), person("p3")]])
        nodes = [0x1A]
        await watch.refresh()
        XCTAssertEqual(watch.record?.topic, "new-topic", "the hub's alert topic is kept")
        XCTAssertEqual(watch.newNearby, 1)
        XCTAssertTrue(watch.inHome, "Apple Home has the hub's node")
        XCTAssertEqual(watch.asks.map(\.cid), ["p2"])
        XCTAssertEqual(watch.everyone?.count, 3)
        XCTAssertFalse(watch.inAlexa)
        hubSide.on(HubApi.info, hubInfoAnswer(homes: [["node": "1B", "vendor": 4631]]))
        await watch.refresh()
        XCTAssertTrue(watch.inAlexa)
    }
    func testAnOwnerMadeAGuestIsNoted() async throws {
        try await connectAsOwner(topic: "ht")
        hubSide.on(HubApi.keys, ["ok": 1, "keys": [person("me", owner: 0, me: 1)]])
        await watch.refresh()
        XCTAssertFalse(watch.isOwner)
        XCTAssertEqual(HubWatch.loadRecord()?.owner, false)
        hubSide.on(HubApi.keys, ["ok": 1, "keys": [person("me", owner: 1, me: 1)]])
        await watch.refresh()
        XCTAssertTrue(watch.isOwner, "and back")
    }
    func testTwoMissesInARowMakeItUnreachable() async throws {
        try await connectAsOwner()
        hubSide.on(HubApi.info, hubInfoAnswer(new: [["ble": "aa", "rssi": -60]]))
        await watch.refresh()
        XCTAssertEqual(watch.newNearby, 1)
        hubSide.fail(HubApi.info, TiltError("no answer"))
        await watch.refresh()
        XCTAssertEqual(watch.answering, true, "one miss is not enough")
        XCTAssertEqual(watch.statusWord, "Connected")
        await watch.refresh()
        XCTAssertEqual(watch.answering, false)
        XCTAssertEqual(watch.statusWord, "Unreachable")
        XCTAssertEqual(watch.newNearby, 0)
    }
    func testTheFirstCheckFailingIsUnreachableAtOnce() async throws {
        try await connectAsOwner()
        watch.stop()                                    // ask afresh: not asked yet
        XCTAssertNil(watch.answering)
        XCTAssertEqual(watch.statusWord, "Checking…")
        hubSide.fail(HubApi.info, TiltError("no answer"))
        await watch.refresh()
        XCTAssertEqual(watch.answering, false)
    }
    func testAHubThatForgotThisIPhoneIsForgottenHereWithOneNotice() async throws {
        try await connectAsOwner()
        var dropped = 0
        watch.rooms.attach(adopt: { _, _, _ in }, drop: { dropped += 1 })
        hubSide.fail(HubApi.info, LinkProblem.notPaired)
        await watch.refresh()
        XCTAssertNil(watch.record)
        XCTAssertEqual(dropped, 1, "its rooms go with it")
        XCTAssertEqual(watch.notice, "The Tilt Hub does not know this iPhone anymore: it was reset, or an owner removed you. Connect to it again from the Blinds page.")
        XCTAssertNil(HubWatch.loadRecord())
        XCTAssertNil(Keychain.load("hub-h1"))
    }
    func testARequestTheHubNoLongerHasJustGoes() async throws {
        watch.noteFound(.init(host: "10.0.0.2", id: "h1", owned: true))
        pairing.wait = 1
        try await watch.askToJoin()
        hubSide.fail(HubApi.info, LinkProblem.notPaired)
        await watch.refresh()
        XCTAssertNil(watch.record)
        XCTAssertNil(watch.notice)
    }
    /// Checks overlap: an answer for a record that has since gone is dropped, whatever it was.
    func testAnAnswerForAGoneRecordIsDropped() async throws {
        let answers: [(String) throws -> Data] = [{ _ in json(hubInfoAnswer(new: [["ble": "aa", "rssi": -60]])) },
                                                  { _ in throw LinkProblem.waiting }, { _ in throw LinkProblem.notPaired },
                                                  { _ in throw TiltError("no answer") }]
        for answer in answers {
            hubSide.on(HubApi.info, hubInfoAnswer())
            try await connectAsOwner()
            let w = watch!
            hubSide.on(HubApi.info) { [self] c in meanwhile { w.forgetHere() }; return try answer(c) }
            await watch.refresh()
            XCTAssertNil(watch.record)
            XCTAssertNil(watch.notice)
            XCTAssertNil(watch.answering)
            XCTAssertEqual(watch.newNearby, 0)
        }
        hubSide.on(HubApi.info, hubInfoAnswer())
        try await connectAsOwner()
        let w = watch!
        hubSide.on(HubApi.keys) { [self] _ in meanwhile { w.forgetHere() }; return json(["ok": 1, "keys": [person("me", owner: 1, me: 1)]]) }
        await watch.refresh()
        XCTAssertNil(watch.everyone, "the people answer for a gone record is dropped too")
    }

    // ---- the banner
    func testTheNewControllerBannerIsForAnOwnerAndQuietAfterASetup() async throws {
        XCTAssertFalse(watch.showBanner(added: []), "not connected")
        try await connectAsOwner()
        XCTAssertFalse(watch.showBanner(added: []), "nothing new")
        hubSide.on(HubApi.info, hubInfoAnswer(c: [hubMember("c9", own: 0)]))
        await watch.refresh()
        XCTAssertTrue(watch.showBanner(added: []), "on the hub with nobody owning it")
        XCTAssertFalse(watch.showBanner(added: ["c9"]), "this app added it")
        watch.justAdded()
        XCTAssertFalse(watch.showBanner(added: []), "quiet for a few minutes")
        watch.quietUntil = .distantPast
        hubSide.on(HubApi.info, hubInfoAnswer(new: [["ble": "aa", "rssi": -60]]))
        await watch.refresh()
        XCTAssertTrue(watch.showBanner(added: []), "advertising near the hub")
    }

    // ---- the hub's key on a controller
    func testTheHubsOwnRequestIsReadFromTheLastCheck() async throws {
        try await connectAsOwner()
        hubSide.on(HubApi.info, hubInfoAnswer(c: [hubMember("c1", hubCid: "hk1")]))
        let asked = await watch.hubCid(for: "c1")
        XCTAssertEqual(asked, "hk1", "not read yet: asked")
        hubSide.on(HubApi.info, hubInfoAnswer())
        let again = await watch.hubCid(for: "c1")
        XCTAssertEqual(again, "hk1", "from the last check, not asked again")
        let none = await watch.hubCid(for: "c2")
        XCTAssertNil(none)
    }

    // ---- leaving
    func testLeavingForgetsTheHub() async throws {
        try await connectAsOwner(topic: "ht")
        hubSide.on(HubApi.leave, ["ok": 1])
        try await watch.leave()
        XCTAssertNil(watch.record)
        XCTAssertTrue(hubSide.sent.contains(HubApi.leave))
    }
    func testTheOnlyOwnerCannotLeaveWhileOthersAreIn() async throws {
        try await connectAsOwner()
        hubSide.on(HubApi.leave, ["ok": 0, "err": "you are its only owner"])
        await XCTAssertThrowsAsync(try await self.watch.leave(), "You are its only owner")
        XCTAssertNotNil(watch.record, "still connected")
    }
    func testAWaitingRequestIsTakenBack() async throws {
        watch.noteFound(.init(host: "10.0.0.2", id: "h1", owned: true))
        pairing.wait = 1
        try await watch.askToJoin()
        hubSide.fail(HubApi.leave, LinkProblem.notPaired)
        try await watch.leave()
        XCTAssertNil(watch.record)
        XCTAssertEqual(hubSide.sent.last, HubApi.leave)
    }
    func testResettingThePeopleForgetsTheHubHereToo() async throws {
        try await connectAsOwner()
        hubSide.on(HubApi.resetPeople, ["ok": 1])
        try await watch.resetPeople()
        XCTAssertNil(watch.record)
    }
    func testARestartIsAskedAfresh() async throws {
        try await connectAsOwner()
        hubSide.on(HubApi.info, hubInfoAnswer(new: [["ble": "aa", "rssi": -60]]))
        await watch.restarted()
        XCTAssertEqual(watch.newNearby, 1)
    }

    // ---- saved
    func testANewAddressForTheConnectedHubIsKept() async throws {
        try await connectAsOwner()
        watch.noteFound(.init(host: "10.0.0.7", id: "h1", owned: true))
        XCTAssertEqual(watch.record?.host, "10.0.0.7")
        XCTAssertEqual(HubWatch.loadRecord()?.host, "10.0.0.7")
        watch.noteFound(.init(host: "10.0.0.8", id: "other", owned: true))
        XCTAssertEqual(watch.record?.host, "10.0.0.7", "another hub's address is not this one's")
    }
    func testARecordSavedByAnOlderBuildInUserDefaultsIsRead() throws {
        let r = HubRecord(id: "h1", host: "10.0.0.2", cid: "0102", owner: true)
        UserDefaults.standard.set(try JSONEncoder().encode(r), forKey: HubWatch.recordKey)
        XCTAssertEqual(HubWatch.loadRecord(), r)
        XCTAssertEqual(HubWatch(client: { _ in nil }).record, r)
        UserDefaults.standard.removeObject(forKey: HubWatch.recordKey)
    }
    /// The real ways in: the saved record's secured client (here the demo hub, which answers inside the app).
    func testWithNothingGivenTheSavedHubIsAskedThroughItsRecord() async throws {
        Keychain.save("hub-h1", Data(repeating: 1, count: 32))
        Keychain.save(HubWatch.recordKey, try JSONEncoder().encode(HubRecord(id: "h1", host: Demo.host, cid: "0102", owner: true)))
        let w = HubWatch()
        await w.refresh()
        XCTAssertEqual(w.answering, true)
        XCTAssertEqual(w.info?.c.first?.id, Demo.id)
        Keychain.delete("hub-h1")
    }
    func testTheSecuredClientNeedsTheKey() async {
        let r = HubRecord(id: "h1", host: Demo.host, cid: "0102", owner: true)
        XCTAssertNil(HubWatch.client(r), "no key")
        Keychain.save("hub-h1", Data(repeating: 1, count: 32))
        XCTAssertNotNil(HubWatch.client(r))
        XCTAssertNil(HubWatch.client(HubRecord(id: "h1", host: Demo.host, cid: "not hex", owner: true)))
        let none = await HubWatch.fetchInfo()
        XCTAssertNil(none, "no record saved")
        Keychain.save(HubWatch.recordKey, try! JSONEncoder().encode(r))
        let demo = await HubWatch.fetchInfo()
        XCTAssertEqual(demo?.c.first?.id, Demo.id, "the demo hub answers")
        Keychain.delete("hub-h1")
    }
}

/// `try await` that must throw `message`.
func XCTAssertThrowsAsync<T>(_ body: @autoclosure () async throws -> T, _ message: String, file: StaticString = #filePath, line: UInt = #line) async {
    do { _ = try await body(); XCTFail("did not throw", file: file, line: line) }
    catch { XCTAssertEqual(error.localizedDescription, message, file: file, line: line) }
}
