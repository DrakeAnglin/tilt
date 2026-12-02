// The app's list of controllers (Tilt/Model.swift, AppModel): the saved list, add, adopt, remove, rename, the demo
// room. Fake controllers answer, and Pairing is a fake controller's half.
import CloudKit
import CryptoKit
import XCTest
@testable import Tilt

@MainActor
final class AppModelTests: XCTestCase {
    private var sides: [String: FakeTransport] = [:]
    private var pairing: FakePairing!
    private var cloud: FakeCloud!
    private var log: NoticeLog!
    private var hub: HubWatch!

    override func setUp() {
        Launch.current.startFresh()
        sides = [:]
        ["records", "a", "b", "c1", "nokey", HubWatch.recordKey].forEach(Keychain.delete)
        pairing = FakePairing()
        cloud = FakeCloud(); Cloud.db = cloud
        log = NoticeLog()
        hub = HubWatch(client: { _ in nil })
    }
    override func tearDown() { Cloud.db = nil; log.restore(); Keychain.delete(HubWatch.recordKey) }

    /// The fake controller with this id (made on first use), answering its state and that it is in.
    private func side(_ id: String) -> FakeTransport {
        if let s = sides[id] { return s }
        let s = FakeTransport()
        s.on(Api.state, stateAnswer(name: id))
        s.on(Api.keys, ["keys": [person("me", owner: 1, me: 1)]])
        s.on(Api.leave, ["ok": 1])
        s.on("/api/keyname", ["ok": 1])
        sides[id] = s
        return s
    }
    private func model(hub: HubWatch? = nil) -> AppModel {
        AppModel(hub: hub ?? self.hub, send: pairing.send, client: { [unowned self] r, _ in ControllerClient(transport: side(r.id)) })
    }
    private func saved(_ records: [ControllerRecord], keys: [String]) {
        UserDefaults.standard.set(try! JSONEncoder().encode(records), forKey: Prefs.controllers)
        for k in keys { Keychain.save(k, Data(repeating: 1, count: 32)) }
    }
    private func rec(_ id: String, waiting: Bool? = nil, topic: String? = nil, viaHub: Bool? = nil) -> ControllerRecord {
        ControllerRecord(id: id, name: "Room \(id)", host: "10.0.0.2/c/\(id)", cid: "me", owner: waiting != true, waiting: waiting,
                         code: waiting == true ? "1234" : nil, topic: topic, viaHub: viaHub)
    }

    // ---- the saved list
    func testTheSavedListOpensWithItsKeys() {
        saved([rec("a"), rec("b", waiting: true), rec("nokey")], keys: ["a", "b"])
        let m = model()
        XCTAssertEqual(m.controllers.map(\.id), ["a"])
        XCTAssertEqual(m.waiting.map(\.id), ["b"])
        XCTAssertEqual(TiltActions.records().map(\.id), ["a"], "for the widget and Siri")
        XCTAssertEqual(m.joinProgress("a"), .approved)
        XCTAssertEqual(m.joinProgress("b"), .waiting(code: "1234"))
        XCTAssertEqual(m.joinProgress("zz"), .gone)
    }

    // ---- adding
    func testANewControllerIsAddedOverBluetoothNotFromHere() async {
        pairing.hello["owned"] = 0
        let m = model()
        await XCTAssertThrowsAsync(try await m.add(host: "10.0.0.2/c/c1"), "This controller has no owner yet: add it over Bluetooth instead.")
        XCTAssertTrue(m.controllers.isEmpty)
    }
    func testAskingToJoinWaitsAndTellsTheOwners() async throws {
        pairing.wait = 1; pairing.topic = "t1"
        side("c1").fail(Api.state, LinkProblem.waiting)          // not let in yet
        let m = model()
        try await m.add(host: "10.0.0.2/c/c1")
        XCTAssertEqual(pairing.paths, ["/x/hello", "/x/ask"])
        XCTAssertEqual(m.waiting.map(\.id), ["c1"])
        XCTAssertTrue(m.controllers.isEmpty)
        XCTAssertEqual(Keychain.load("c1"), pairing.key.map { $0.withUnsafeBytes { Data($0) } })
        XCTAssertEqual(log.asked, 1, "notices are asked for once a controller is added")
        await eventually("join posted") { self.cloud.records["join-0102030405060708"] != nil }
        XCTAssertEqual(cloud.records["join-0102030405060708"]?["room"] as? String, "Den")
        if case .waiting = m.joinProgress("c1") {} else { XCTFail("waiting") }
        m.stopAll()
    }
    func testLetInTheWaitingControllerMovesToTheList() async throws {
        pairing.wait = 1
        let m = model()
        try await m.add(host: "10.0.0.2/c/c1")
        let c = m.waiting[0]
        c.record.waiting = nil
        c.changed?()
        XCTAssertEqual(m.controllers.map(\.id), ["c1"])
        XCTAssertTrue(m.waiting.isEmpty)
        m.stopAll()
    }
    func testRecoveringReturnsTheBlindToTurn() async throws {
        pairing.owner = 1; pairing.blindName = "Blind 2"
        let m = model()
        let blind = try await m.recover(host: "10.0.0.2/c/c1")
        XCTAssertEqual(blind, "Blind 2")
        XCTAssertEqual(pairing.paths, ["/x/hello", "/x/recover"])
        XCTAssertEqual(m.controllers.map(\.id), ["c1"])
        m.stopAll()
    }
    func testAdoptingAgainReplacesTheOldOne() async throws {
        pairing.owner = 1
        let m = model()
        _ = try await m.recover(host: "10.0.0.2/c/c1")
        _ = try await m.recover(host: "10.0.0.2/c/c1")
        XCTAssertEqual(m.controllers.count, 1)
        m.stopAll()
    }

    // ---- the demo room
    func testTheDemoRoomIsAddedOnce() {
        let m = model()
        m.addDemo(); m.addDemo()
        XCTAssertEqual(m.controllers.map(\.id), [Demo.id])
        XCTAssertTrue(m.hasDemo)
        m.remove(m.controllers[0])
        XCTAssertFalse(m.hasDemo)
    }

    // ---- moving and removing
    func testAControllerAtANewAddressIsFollowed() async {
        saved([rec("a"), rec("b")], keys: ["a", "b"])
        let m = model()
        m.noteFound([FoundController(id: "a", name: "Room a", host: "10.0.0.5/c/a", owned: true),
                     FoundController(id: "b", name: "Room b", host: "10.0.0.2/c/b", owned: true),
                     FoundController(id: "z", name: "Other", host: "10.0.0.6/c/z", owned: true)])
        XCTAssertEqual(m.controllers[0].record.host, "10.0.0.5/c/a")
        await eventually("moved") { self.side("a").moved == ["10.0.0.5/c/a"] }
        XCTAssertTrue(side("b").moved.isEmpty, "same address")
        XCTAssertEqual(TiltActions.records().first?.host, "10.0.0.5/c/a", "saved")
    }
    func testRemovingAWaitingRequestTakesItBack() async {
        saved([rec("a", waiting: true, topic: "t1")], keys: ["a"])
        let m = model()
        m.remove(m.waiting[0])
        XCTAssertTrue(m.waiting.isEmpty)
        XCTAssertNil(Keychain.load("a"))
        await eventually("left") { self.side("a").sent.contains(Api.leave) }
    }
    func testADeniedRequestIsNotTakenBack() async {
        saved([rec("a", waiting: true)], keys: ["a"])
        let m = model()
        m.waiting[0].denied = true
        m.remove(m.waiting[0])
        await settle()
        XCTAssertFalse(side("a").sent.contains(Api.leave))
    }
    func testEraseAllStartsOver() {
        saved([rec("a"), rec("b", waiting: true)], keys: ["a", "b"])
        Pending.save("p1", Paired(cid: Data([1]), key: SymmetricKey(size: .bits256), owner: true))
        let m = model()
        m.eraseAll()
        XCTAssertTrue(m.controllers.isEmpty && m.waiting.isEmpty)
        XCTAssertNil(Pending.load("p1"), "an unfinished setup goes too")
        XCTAssertTrue(TiltActions.records().isEmpty)
        XCTAssertTrue(model().controllers.isEmpty)
    }
    func testARemovedRoomGoesWithANotice() {
        saved([rec("a")], keys: ["a"])
        let m = model()
        let c = m.controllers[0]
        c.removed = true
        c.changed?()
        XCTAssertTrue(m.controllers.isEmpty)
        XCTAssertEqual(m.notice, TiltWords.roomGone("Room a"))
    }
    /// A room the hub no longer lists for this phone (unticked) goes quietly.
    func testARoomUntickedOnTheHubGoesQuietly() async {
        Keychain.save(HubWatch.recordKey, try! JSONEncoder().encode(HubRecord(id: "h1", host: "10.0.0.2", cid: "0102", owner: false)))
        let hubSide = FakeTransport()
        hubSide.on(HubApi.info, hubInfoAnswer(c: [hubMember("b")]))
        let hub = HubWatch(client: { _ in HubClient(transport: hubSide) }, appleNodes: { nil })
        saved([rec("a", viaHub: true), rec("b", viaHub: true)], keys: ["a", "b"])
        let m = model(hub: hub)
        await hub.refresh()                             // the hub lists only "b" for this phone now
        let a = m.controllers.first { $0.id == "a" }!
        a.removed = true
        a.changed?()
        XCTAssertEqual(m.controllers.map(\.id), ["b"])
        XCTAssertNil(m.notice)
    }
    func testTheHubForgettingThisPhoneDropsItsRooms() async {
        Keychain.save(HubWatch.recordKey, try! JSONEncoder().encode(HubRecord(id: "h1", host: "10.0.0.2", cid: "0102", owner: false)))
        let hubSide = FakeTransport()
        hubSide.fail(HubApi.info, LinkProblem.notPaired)
        let hub = HubWatch(client: { _ in HubClient(transport: hubSide) }, appleNodes: { nil })
        saved([rec("a", viaHub: true), rec("b")], keys: ["a", "b"])
        let m = model(hub: hub)
        await hub.refresh()
        XCTAssertEqual(m.controllers.map(\.id), ["b"])
    }

    // ---- starting
    func testAPhoneRemovedWhileAwayFindsOutOnStart() async {
        saved([rec("a")], keys: ["a"])
        cloud.records["gone-me"] = { let r = CKRecordMaker.gone("me"); r["proof"] = Cloud.proof(key: SymmetricKey(data: Data(repeating: 1, count: 32))); return r }()
        let m = model()
        m.startAll()
        await eventually("removed") { m.controllers.isEmpty }
        m.stopAll()
        XCTAssertEqual(m.notice, TiltWords.roomGone("Room a"))
    }
    func testStartPollsEveryController() async {
        saved([rec("a"), rec("b", waiting: true)], keys: ["a", "b"])
        let m = model()
        m.startAll()
        await eventually("asked") { self.side("a").sent.contains(Api.state) && self.side("b").sent.contains(Api.state) }
        m.stopAll()
    }

    func testAPullAsksEveryControllerTheWaitingOnesToo() async {
        saved([rec("a"), rec("b", waiting: true)], keys: ["a", "b"])
        let m = model()
        m.startAll()
        await eventually("asked") { self.side("a").sent.contains(Api.state) && self.side("b").sent.contains(Api.state) }
        let a = side("a").sent.filter { $0 == Api.state }.count, b = side("b").sent.filter { $0 == Api.state }.count
        await m.refresh()
        XCTAssertGreaterThan(side("a").sent.filter { $0 == Api.state }.count, a)
        XCTAssertGreaterThan(side("b").sent.filter { $0 == Api.state }.count, b)
        m.stopAll()
    }

    // ---- this person's name
    func testRenamingTellsEveryControllerAndTheHub() async {
        Keychain.save(HubWatch.recordKey, try! JSONEncoder().encode(HubRecord(id: "h1", host: "10.0.0.2", cid: "0102", owner: true)))
        let hubSide = FakeTransport()
        hubSide.on("/api/keyname", ["ok": 1])
        let hub = HubWatch(client: { _ in HubClient(transport: hubSide) }, appleNodes: { nil })
        saved([rec("a")], keys: ["a"])
        let m = model(hub: hub)
        m.rename(to: "  Pat Doe  ")
        XCTAssertEqual(AppModel.savedName, "Pat Doe")
        XCTAssertEqual(AppModel.myName, "Pat Doe")
        await eventually("renamed") { self.side("a").sent.contains(Api.rename(cid: "me", to: "Pat Doe")) && hubSide.sent.contains(HubApi.rename(to: "Pat Doe")) }
        m.rename(to: "   ")
        XCTAssertEqual(AppModel.savedName, "Pat Doe", "an empty name is not taken")
    }
    func testANameThatDidNotArriveIsSentWhenItNextAnswers() async {
        Keychain.save(HubWatch.recordKey, try! JSONEncoder().encode(HubRecord(id: "h1", host: "10.0.0.2", cid: "0102", owner: true)))
        let hubSide = FakeTransport()
        hubSide.on("/api/keyname", ["ok": 0, "err": "unknown command"])        // a hub too old to rename: answered
        let hub = HubWatch(client: { _ in HubClient(transport: hubSide) }, appleNodes: { nil })
        saved([rec("a"), rec("b")], keys: ["a", "b"])
        side("a").fail("/api/keyname", URLError(.timedOut))
        let m = model(hub: hub)
        m.rename(to: "Pat")
        await eventually("both asked") { self.side("a").sent.contains(Api.rename(cid: "me", to: "Pat")) && self.side("b").sent.contains(Api.rename(cid: "me", to: "Pat")) && hubSide.sent.contains(HubApi.rename(to: "Pat")) }
        await eventually("a owes it") { NameOwed.ids == ["a"] }
        try? await Task.sleep(for: .milliseconds(100))
        XCTAssertEqual(NameOwed.ids, ["a"], "only the one that did not answer; a refusal is an answer")
        side("a").on("/api/keyname", ["ok": 1])
        m.startAll()
        await eventually("told on its next good poll") { NameOwed.ids.isEmpty }
        m.stopAll()
        XCTAssertEqual(side("a").sent.filter { $0 == Api.rename(cid: "me", to: "Pat") }.count, 2, "sent once more")
        XCTAssertEqual(side("b").sent.filter { $0.hasPrefix("/api/keyname") }.count, 1, "b already has it")
    }
    func testTheHubIsSentANameItMissedOnItsNextAnswer() async {
        Keychain.save(HubWatch.recordKey, try! JSONEncoder().encode(HubRecord(id: "h1", host: "10.0.0.2", cid: "0102", owner: true)))
        let hubSide = FakeTransport()
        hubSide.fail("/api/keyname", URLError(.timedOut))
        hubSide.on(HubApi.info, hubInfoAnswer())
        hubSide.on(HubApi.keys, ["ok": 1, "keys": [person("me", owner: 1, me: 1)]])
        let hub = HubWatch(client: { _ in HubClient(transport: hubSide) }, appleNodes: { nil })
        model(hub: hub).rename(to: "Sam")
        await eventually("the hub owes it") { NameOwed.ids == ["h1"] }
        hubSide.on("/api/keyname", ["ok": 1])
        await hub.refresh()
        XCTAssertEqual(NameOwed.ids, [])
        XCTAssertEqual(hubSide.sent.filter { $0 == HubApi.rename(to: "Sam") }.count, 2)
        await hub.refresh()
        XCTAssertEqual(hubSide.sent.filter { $0 == HubApi.rename(to: "Sam") }.count, 2, "not sent again once it has it")
    }
    func testADeviceNameIsNotAPersonsName() {
        UserDefaults.standard.set("iPhone", forKey: Prefs.myName)
        XCTAssertNil(AppModel.savedName)
        UserDefaults.standard.set("", forKey: Prefs.myName)
        XCTAssertNil(AppModel.savedName)
        XCTAssertFalse(AppModel.myName.isEmpty, "the device's name until one is given")
    }
}

enum CKRecordMaker {
    static func gone(_ cid: String) -> CKRecord { CKRecord(recordType: "Gone", recordID: CKRecord.ID(recordName: "gone-\(cid)")) }
}
