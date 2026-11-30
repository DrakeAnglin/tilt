// One controller as the app knows it (Tilt/Model.swift, Controller): the polling loop, Online / Asleep / Unreachable,
// Join requests, removed and denied, and the commands. A fake controller answers.
import CryptoKit
import XCTest
@testable import Tilt

@MainActor
final class ControllerModelTests: XCTestCase {
    private var side: FakeTransport!
    private var log: NoticeLog!
    private var hubSide: FakeTransport!
    private var hub: HubWatch!

    override func setUp() {
        Launch.current.startFresh()
        log = NoticeLog()
        side = FakeTransport()
        side.on(Api.state, stateAnswer())
        side.on(Api.keys, ["keys": [person("me", owner: 1, me: 1)]])
        hubSide = FakeTransport()
        hub = HubWatch(client: { _ in nil })
    }
    override func tearDown() { log.restore(); Keychain.delete(HubWatch.recordKey) }

    private func record(host: String = "10.0.0.9", owner: Bool = true, waiting: Bool? = nil, topic: String? = nil) -> ControllerRecord {
        ControllerRecord(id: "c1", name: "Den", host: host, cid: "me", owner: owner, waiting: waiting, topic: topic)
    }
    private func controller(_ r: ControllerRecord? = nil, hub: HubWatch? = nil) -> Controller {
        Controller(record: r ?? record(), client: ControllerClient(transport: side), hub: hub ?? self.hub)
    }
    /// A hub this phone is connected to (as its owner), answered by `hubSide`.
    private func connectedHub(info: [String: Any]) -> HubWatch {
        Keychain.save(HubWatch.recordKey, try! JSONEncoder().encode(HubRecord(id: "h1", host: "10.0.0.2", cid: "0102", owner: true)))
        hubSide.on(HubApi.info, info)
        let s = hubSide!
        return HubWatch(client: { _ in HubClient(transport: s) }, appleNodes: { nil })
    }

    func testAControllerWithItsKeyTalksThroughItsAddress() async throws {
        let demo = Controller(record: ControllerRecord(id: Demo.id, name: "Demo", host: Demo.host, cid: "demo", owner: true), key: SymmetricKey(size: .bits256))
        XCTAssertTrue(demo.hub === HubWatch.shared)
        let s = try await demo.client.state()
        XCTAssertFalse(s.b.isEmpty, "the demo room answers inside the app")
    }

    // ---- reach
    func testOnlineAsleepOrUnreachable() throws {
        let c = controller()
        XCTAssertEqual(c.reach, .unreachable, "never seen")
        XCTAssertEqual(c.awayLine, "Unreachable")
        c.lastSeen = Date().addingTimeInterval(-60)
        c.state = try JSONDecoder().decode(ControllerState.self, from: json(stateAnswer()))
        XCTAssertEqual(c.reach, .asleep, "on battery, seen lately")
        c.lastSeen = Date().addingTimeInterval(-16 * 60)
        XCTAssertEqual(c.reach, .unreachable, "not for 15 minutes")
        c.lastSeen = Date()
        c.state = try JSONDecoder().decode(ControllerState.self, from: json(stateAnswer(st: "charging")))
        XCTAssertEqual(c.reach, .unreachable, "on the cable it does not doze")
        c.online = true
        XCTAssertEqual(c.reach, .online)
    }
    func testLastSeenIsKeptForTheNextLaunch() async {
        let c = controller()
        c.start()
        await eventually("seen") { c.lastSeen != nil }
        c.stop()
        XCTAssertNotNil(controller().lastSeen)
    }

    // ---- the polling loop
    func testThePollReadsTheState() async {
        let c = controller()
        c.start(); c.start()                            // once
        await eventually("online") { c.online && c.state?.name == "Den" }
        c.stop()
        XCTAssertNil(c.lastError)
        XCTAssertFalse(c.needsUpdate)
    }
    func testAPullAsksAgainAndReturnsWithTheAnswer() async {
        let c = controller()
        c.start()
        await eventually("first answer") { c.state != nil }
        let asked = side.sent.filter { $0 == Api.state }.count
        let t = Date()
        await c.refresh()
        XCTAssertGreaterThan(side.sent.filter { $0 == Api.state }.count, asked, "the pull asked again")
        XCTAssertLessThan(Date().timeIntervalSince(t), Double(Refresh.limit.components.seconds), "back before the limit")
        c.stop()
        let s = Date()
        await c.refresh()
        XCTAssertLessThan(Date().timeIntervalSince(s), 0.5, "a stopped controller returns at once")
    }
    func testAnOldFirmwareNeedsAnUpdate() async {
        side.on(Api.state, stateAnswer(v: "1.0.0"))
        let c = controller()
        c.start()
        await eventually("state") { c.state != nil }
        c.stop()
        XCTAssertTrue(c.needsUpdate)
    }
    func testThreeMissesInARowAreUnreachable() async {
        side.fail(Api.state, TiltError("no answer"))
        let c = controller()
        c.online = true
        c.boost = true                                  // ask often
        c.start()
        await eventually("offline") { !c.online }
        c.stop()
        XCTAssertGreaterThanOrEqual(side.sent.filter { $0 == Api.state }.count, 3)
    }
    func testWaitingForAnOwnerIsOnline() async {
        side.fail(Api.state, LinkProblem.waiting)
        let c = controller(record(owner: false, waiting: true))
        c.start()
        await eventually("online") { c.online }
        c.stop()
        XCTAssertNil(c.state)
    }
    func testTurnedDownWhileWaiting() async {
        side.fail(Api.state, LinkProblem.notPaired)
        let c = controller(record(owner: false, waiting: true))
        c.start()
        await eventually("denied") { c.denied }
        XCTAssertFalse(c.removed)
    }
    func testRemovedByAnOwner() async {
        side.fail(Api.state, LinkProblem.notPaired)
        let c = controller()
        var told = 0
        c.changed = { told += 1 }
        c.start()
        await eventually("removed") { c.removed }
        XCTAssertEqual(told, 1)
        XCTAssertFalse(c.denied)
    }
    func testLetInTheRecordIsSaved() async {
        side.on(Api.state, stateAnswer(me: 0, topic: "t1"))
        let c = controller(record(owner: false, waiting: true))
        var told = 0
        c.changed = { told += 1 }
        c.start()
        await eventually("let in") { c.record.waiting == nil }
        c.stop()
        XCTAssertEqual(c.record.topic, "t1")
        XCTAssertGreaterThanOrEqual(told, 1)
    }
    func testAnOwnerSeesTheOpenRequests() async {
        side.on(Api.state, stateAnswer(asks: 1, topic: "t1"))
        side.on(Api.keys, ["keys": [person("me", owner: 1, me: 1), person("p2", wait: 1)]])
        let c = controller()
        c.start()
        await eventually("requests") { c.requests.map(\.cid) == ["p2"] }
        c.stop()
    }
    func testALowBatteryOffTheHubIsToldByThePhone() async {
        side.on(Api.state, stateAnswer(pct: 10))
        let c = controller()
        c.start()
        await eventually("notice") { !log.posted.isEmpty }
        c.stop()
        XCTAssertEqual(log.posted.first?.content.title, "Den: battery low")
    }
    /// Set up before the controller knew the hub's key: the hub's waiting request is let in and marked.
    func testOnAHubTheHubsRequestIsLetIn() async {
        let hub = connectedHub(info: hubInfoAnswer(c: [hubMember("c1", hubCid: "hk")]))
        side.on(Api.state, stateAnswer(hkey: 0))
        side.on(Api.keys, ["keys": [person("me", owner: 1, me: 1), person("hk", wait: 1)]])
        side.on("/api/approve", ["ok": 1])
        side.on("/api/hubkey", ["ok": 1])
        let c = controller(record(host: "10.0.0.2/c/c1"), hub: hub)
        c.start()
        await eventually("marked") { side.sent.contains(Api.hubKey(cid: "hk")) }
        c.stop()
        XCTAssertTrue(side.sent.contains(Api.approve(cid: "hk", true, owner: false)))
        XCTAssertTrue(log.posted.isEmpty, "on a hub the hub tells of the battery")
    }

    // ---- Join requests and people
    func testTheHubsOwnRequestIsNotShown() async {
        side.on(Api.keys, ["keys": [person("me", owner: 1, me: 1), person("hk", wait: 1), person("p2", wait: 1)]])
        side.on("/api/approve", ["ok": 1])
        side.on("/api/hubkey", ["ok": 1])
        let owner = controller(record(host: "10.0.0.2/c/c1"), hub: connectedHub(info: hubInfoAnswer(c: [hubMember("c1", hubCid: "hk")])))
        await owner.loadRequests()
        XCTAssertEqual(owner.requests.map(\.cid), ["p2"], "an Owner lets the hub in, unseen")
        let guest = controller(record(host: "10.0.0.2/c/c1", owner: false), hub: connectedHub(info: hubInfoAnswer(c: [hubMember("c1", hubCid: "hk")])))
        await guest.loadRequests()
        XCTAssertEqual(guest.requests.map(\.cid), ["p2"])
        side.fail(Api.keys, TiltError("no answer"))
        await guest.loadRequests()
        XCTAssertEqual(guest.requests.map(\.cid), ["p2"], "no answer: as it was")
    }
    func testThePeopleListLeavesTheHubOutAndNotesThisPhonesRole() async throws {
        side.on(Api.keys, ["keys": [person("hk"), person("p2"), person("me", owner: 0, me: 1)]])
        let c = controller(record(host: "10.0.0.2/c/c1"), hub: connectedHub(info: hubInfoAnswer(c: [hubMember("c1", hubCid: "hk")])))
        var told = 0
        c.changed = { told += 1 }
        let people = try await c.people()
        XCTAssertEqual(people.map(\.cid), ["me", "p2"], "this phone first, the hub left out")
        XCTAssertFalse(c.record.owner, "an Owner made this phone a Guest")
        XCTAssertEqual(told, 1)
        _ = try await c.people()
        XCTAssertEqual(told, 1, "no change, nothing saved")
        let off = controller()
        side.on(Api.keys, ["keys": [person("me", owner: 1, me: 1)]])
        _ = try await off.people()
    }
    func testAnsweringARequest() async {
        side.on("/api/approve", ["ok": 1])
        let c = controller()
        let p = PhoneKey(cid: "p2", name: "Pat", owner: 0, me: 0, wait: 1, code: "1234")
        await c.answer(p, approve: true, owner: true)
        XCTAssertTrue(side.sent.contains(Api.approve(cid: "p2", true, owner: true)))
        XCTAssertNil(c.lastError)
        side.on("/api/approve", ["ok": 0, "err": "no such phone"])
        await c.answer(p, approve: false)
        XCTAssertEqual(c.lastError, "No such phone")
    }

    // ---- commands
    func testEachCommandIsSent() async throws {
        side.on("/api/go", ["ok": 1])
        side.on(Api.stop, ["ok": 1])
        side.on("/api/jog", ["ok": 1])
        let c = controller()
        c.state = try JSONDecoder().decode(ControllerState.self, from: json(stateAnswer()))
        c.go(blind: 0, tilt: 40)
        c.go(blind: 0, to: "open")
        c.goAll(to: "closed", gently: 5)
        c.goAll(tilt: -20)
        c.stopAll()
        c.jog(blind: 0, dir: 1, percent: 30)
        let want = [Api.go(blind: 0, tilt: 40), Api.go(blind: 0, to: "open"), Api.goAll(to: "closed", gently: 5), Api.go(blind: 0, tilt: -20),
                    Api.stop, Api.jog(blind: 0, dir: 1, percent: 30)]
        await eventually("sent") { Set(want).isSubset(of: side.sent) }
        XCTAssertNil(c.lastError)
    }
    func testAFailedCommandLeavesItsReason() async {
        side.on(Api.stop, ["ok": 0, "err": "busy"])
        let c = controller()
        c.stopAll()
        await eventually("reason") { c.lastError == "Busy" }
    }
}
