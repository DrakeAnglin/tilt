// Bluetooth setup (Tilt/BluetoothSetup.swift): BleSetup against a fake radio, the setup steps against a fake
// controller and hub, and the Pending pairing.
import CoreBluetooth
import CryptoKit
import SwiftUI
import XCTest
@testable import Tilt

/// A radio with one controller in setup mode. It answers each step at once unless told to stay quiet, and answers
/// requests with `answer`.
@MainActor
final class FakeRadio: BleRadio {
    weak var setup: BleSetup?
    let id = UUID()
    var poweredOn = true
    var hearsController = true
    var hasSetupService = true
    var hasCharacteristics = true
    var quietOnConnect = false
    var refusesWrite = false
    var quietOnRead = false
    var answer: (Data) -> Data? = { _ in Data("2{}".utf8) }
    private(set) var log: [String] = []
    init(_ setup: BleSetup) { self.setup = setup }

    private func later(_ f: @escaping @MainActor () -> Void) { Task { @MainActor in f() } }
    func scan(duplicates: Bool) {
        log.append("scan \(duplicates)")
        if hearsController { later { self.setup?.discovered(self.id, name: "Blinds") } }
    }
    func stopScan() { log.append("stop") }
    func connect(_ id: UUID) { log.append("connect"); if !quietOnConnect { later { self.setup?.connected(id) } } }
    func cancel(_ id: UUID) { log.append("cancel") }
    func discoverServices(_ id: UUID, all: Bool) {
        log.append(all ? "services all" : "services")
        later { self.setup?.foundServices(id, setup: self.hasSetupService, note: "services 1") }
    }
    var quietChars = 0
    func discoverCharacteristics(_ id: UUID) {
        log.append("chars")
        if quietChars > 0 { quietChars -= 1; return }
        later { self.setup?.foundCharacteristics(both: self.hasCharacteristics) }
    }
    private var last = Data()
    func write(_ data: Data, to id: UUID) { last = data; later { self.setup?.didWrite(ok: !self.refusesWrite) } }
    func read(_ id: UUID) { if quietOnRead { return }; let a = answer(last); later { self.setup?.didRead(a) } }
}

/// The controller's side of Pairing over Bluetooth (sec.h): hello, and a key exchange that checks.
enum FakeBleController {
    static func hello(owned: Bool, id: String = "ctrl1", boot: String = "a1b2c3d4") -> Data {
        Data("2{\"id\":\"\(id)\",\"name\":\"Study\",\"fw\":\"2.2.0\",\"boot\":\"\(boot)\",\"owned\":\(owned ? 1 : 0),\"net\":\"thread\"}".utf8)
    }
    static func answer(_ request: Data, owned: Bool = false, boot: String = "a1b2c3d4") -> Data? {
        switch request.first {
        case UInt8(ascii: "H"): return hello(owned: owned, boot: boot)
        case UInt8(ascii: "P"):
            guard let j = try? JSONSerialization.jsonObject(with: request.dropFirst()) as? [String: String],
                  let phone = j["pub"].flatMap({ Data(base64Encoded: $0) }),
                  let phoneKey = try? P256.KeyAgreement.PublicKey(x963Representation: phone) else { return Data("4{}".utf8) }
            let mine = P256.KeyAgreement.PrivateKey(), pub = mine.publicKey.x963Representation
            let shared = try! mine.sharedSecretFromKeyAgreement(with: phoneKey).withUnsafeBytes { Data($0) }
            let (_, check) = Secure.pairingKey(shared: shared, phone: phone, controller: pub, salt: Data())
            let mac = Data(HMAC<SHA256>.authenticationCode(for: Data("confirm".utf8), using: check)).prefix(8).hex
            let body: [String: Any] = ["pub": pub.base64EncodedString(), "cid": "00000000000000c1", "check": mac, "owner": 1]
            return Data("2".utf8) + (try! JSONSerialization.data(withJSONObject: body))
        default: return Data("4{}".utf8)
        }
    }
}

@MainActor
final class BleSetupTests: XCTestCase {
    private var radio: FakeRadio!
    private func ble() -> BleSetup {
        let b = BleSetup(radio: { s in let r = FakeRadio(s); self.radio = r; return r })
        b.waits = .init(look: .milliseconds(10), lookTries: 5, connect: .milliseconds(300), answer: .milliseconds(300), rediscover: .milliseconds(50))
        return b
    }
    private let device = BleSetup.Found(id: UUID(), name: "Blinds")

    func testATestRunAsksNothingOfBluetoothUnlessGivenARadio() {
        let b = BleSetup()
        b.start()
        b.stop()
        XCTAssertNil(b.problem)
        XCTAssertTrue(b.found.isEmpty)
    }
    func testStartFindsControllersOnce() async {
        let b = ble()
        b.start()
        b.radioChanged(.poweredOn)
        await eventually("found") { b.found.count == 1 }
        b.start()                                                 // again: scans again, lists it once
        await eventually("scanned twice") { self.radio.log.filter { $0 == "scan false" }.count == 2 }
        XCTAssertEqual(b.found.count, 1)
        radio.poweredOn = false
        b.start()
        XCTAssertEqual(radio.log.filter { $0.hasPrefix("scan") }.count, 2, "no scan while the radio is off")
    }
    func testWhatTheRadioSaysAboutItself() {
        let b = ble()
        b.radioChanged(.poweredOff); XCTAssertEqual(b.problem, "Bluetooth is off. Turn it on in Control Center.")
        b.radioChanged(.unauthorized); XCTAssertEqual(b.problem, "Tilt is not allowed to use Bluetooth. Allow it in Settings > Tilt.")
        b.radioChanged(.unsupported); XCTAssertEqual(b.problem, "This device has no Bluetooth.")
        b.radioChanged(.resetting); XCTAssertEqual(b.problem, "This device has no Bluetooth.", "nothing new to say")
        b.radioChanged(.poweredOn); XCTAssertNil(b.problem)
    }
    func testConnectThenExchange() async throws {
        let b = ble()
        b.start()
        radio.answer = { Data("2".utf8) + $0 }
        try await b.connect(device)
        XCTAssertEqual(Array(radio.log.prefix(3)), ["scan true", "stop", "connect"])
        let back = try await b.exchange(Data("ping".utf8))
        XCTAssertEqual(back, Data("2ping".utf8))
        let (st, d) = try await b.wire.request(Data("x".utf8))
        XCTAssertEqual(st, 200); XCTAssertEqual(d, Data("x".utf8))
        try await b.connect(device)                               // again: the old connection goes first
        XCTAssertTrue(radio.log.contains("cancel"))
        b.stop()
        do { _ = try await b.exchange(Data()); XCTFail("stopped") } catch { XCTAssertEqual(error.localizedDescription, "Bluetooth is not connected.") }
    }
    func testNotReadyAndNotInSetupMode() async {
        let b = ble()
        do { try await b.connect(device); XCTFail("no radio") } catch { XCTAssertEqual(error.localizedDescription, "Bluetooth is not ready.") }
        b.start()
        radio.hearsController = false
        do { try await b.connect(device); XCTFail("not heard") }
        catch { XCTAssertEqual(error.localizedDescription, "The controller is not in setup mode anymore. Unplug it, plug it back in, and try again.") }
    }
    func testAConnectionThatHangsTimesOut() async {
        let b = ble()
        b.start()
        radio.quietOnConnect = true
        do { try await b.connect(device); XCTFail("stuck") } catch { XCTAssertTrue(error.localizedDescription.hasPrefix("Bluetooth got stuck while connecting.")) }
        XCTAssertEqual(radio.log.last, "cancel")
    }
    func testNotATiltController() async {
        let b = ble()
        b.start()
        radio.hasSetupService = false
        do { try await b.connect(device); XCTFail("no service") } catch { XCTAssertEqual(error.localizedDescription, "That is not a Tilt controller.") }
        radio.hasSetupService = true; radio.hasCharacteristics = false
        do { try await b.connect(device); XCTFail("no characteristics") } catch { XCTAssertEqual(error.localizedDescription, "That is not a Tilt controller.") }
    }
    func testTheSetupServiceIsAskedForAgainWhenItIsSlow() async throws {
        let b = ble()
        b.start()
        radio.quietChars = 1                                      // the first look for the characteristics gets no answer
        try await b.connect(device)
        XCTAssertTrue(radio.log.contains("services all"), "asked again for every service")
        b.servicesChanged(radio.id)
        await eventually("read again") { self.radio.log.filter { $0 == "services" }.count == 2 }
    }
    func testAnExchangeFailsWhenTheControllerDoesNot() async throws {
        let b = ble()
        b.start()
        try await b.connect(device)
        radio.refusesWrite = true
        do { _ = try await b.exchange(Data()); XCTFail("refused") } catch { XCTAssertEqual(error.localizedDescription, "The controller did not take the request.") }
        radio.refusesWrite = false
        radio.answer = { _ in nil }
        do { _ = try await b.exchange(Data()); XCTFail("unreadable") } catch { XCTAssertEqual(error.localizedDescription, "The controller's answer could not be read.") }
    }
    func testAnExchangeThatGetsNoAnswerTimesOut() async throws {
        let b = ble()
        b.start()
        try await b.connect(device)
        radio.quietOnRead = true
        do { _ = try await b.exchange(Data("a".utf8)); XCTFail("silent") }
        catch { XCTAssertEqual(error.localizedDescription, "The controller stopped answering over Bluetooth.") }
    }
    func testADroppedLinkEndsTheExchange() async throws {
        let b = ble()
        b.start()
        try await b.connect(device)
        radio.quietOnRead = true
        let t = Task { try await b.exchange(Data("a".utf8)) }
        await eventually("waiting for the answer") { self.radio.log.contains("connect") }
        try? await Task.sleep(for: .milliseconds(50))
        b.disconnected()
        do { _ = try await t.value; XCTFail("dropped") } catch { XCTAssertEqual(error.localizedDescription, "The Bluetooth connection dropped.") }
        do { _ = try await b.exchange(Data()); XCTFail("dropped") } catch { XCTAssertEqual(error.localizedDescription, "Bluetooth is not connected.") }
    }
    func testAFailedConnectSaysSo() async {
        let b = ble()
        b.start()
        radio.quietOnConnect = true
        let t = Task { try await b.connect(device) }
        await eventually("connecting") { self.radio.log.contains("connect") }
        b.failedToConnect()
        do { try await t.value; XCTFail("failed") } catch { XCTAssertEqual(error.localizedDescription, "Could not connect over Bluetooth.") }
    }
}

@MainActor
final class BluetoothSetupFlowTests: XCTestCase {
    override func setUp() { Launch.current.startFresh() }

    private func wire(owned: Bool, boot: String = "a1b2c3d4") -> BluetoothWire {
        BluetoothWire { FakeBleController.answer($0, owned: owned, boot: boot) ?? Data() }
    }
    private func flow(_ wire: BluetoothWire, hub: FakeHub, mine: Set<String> = [],
                      steps: [OnboardingStep] = [.gettingNetwork, .restoring, .joining, .waitingOnHub, .lettingHubIn, .done], fail: Error? = nil) -> BluetoothSetupFlow {
        BluetoothSetupFlow(connect: { wire }, hub: hub, mine: { mine }, onboard: { _, _, _ in
            { _, _, _ in AsyncThrowingStream { c in for s in steps { c.yield(s) }; c.finish(throwing: fail) } }
        }, phoneName: { "Test Phone" })
    }

    func testANewControllerIsPairedAndPutOnTheHub() async {
        let hub = FakeHub(owner: true)
        let f = flow(wire(owned: false), hub: hub)
        await f.begin()
        XCTAssertNil(f.problem)
        XCTAssertEqual(f.step, .choose)
        XCTAssertEqual(f.hello?.name, "Study")
        XCTAssertNotNil(Pending.load("ctrl1"), "kept until setup is done")
        XCTAssertEqual(hub.started, 1); XCTAssertEqual(hub.refreshed, 1)
        await f.joinHub()
        XCTAssertEqual(f.step, .done)
        XCTAssertEqual(hub.added, 1)
        XCTAssertEqual(f.hubStatus, "Letting the hub in…")
    }
    func testAGuestOfTheHubCannotAddAController() async {
        let hub = FakeHub(owner: false)
        let f = flow(wire(owned: false), hub: hub)
        await f.begin()
        XCTAssertEqual(f.step, .choose)
        XCTAssertTrue(f.backups.isEmpty, "a Guest is not shown the hub's backups")
        await f.joinHub()
        XCTAssertEqual(f.problem, "Only the Tilt Hub's owner can add controllers to it.")
        XCTAssertEqual(f.step, .choose)
        XCTAssertEqual(hub.added, 0)
    }
    func testNoHubOnTheWiFi() async {
        let hub = FakeHub(owner: true, connected: false)
        let f = flow(wire(owned: false), hub: hub)
        await f.begin()
        await f.joinHub()
        XCTAssertEqual(f.problem, "The Tilt Hub is not on your Wi-Fi right now. Check it is plugged in, then try again.")
    }
    func testAControllerSomeoneElseOwns() async {
        let f = flow(wire(owned: true), hub: FakeHub(owner: true))
        await f.begin()
        XCTAssertEqual(f.problem, "This controller already has an owner. Ask them to share it with you.")
        XCTAssertEqual(f.step, .connecting)
    }
    func testASetupThisPhoneStartedGoesOn() async {
        Pending.save("ctrl1", Paired(cid: Data(hex: "00000000000000c1")!, key: SymmetricKey(size: .bits256), owner: true))
        let f = flow(wire(owned: true), hub: FakeHub(owner: true))
        await f.begin()
        XCTAssertNil(f.problem)
        XCTAssertEqual(f.step, .choose)
    }
    func testABadBootIdAndAFailedConnect() async {
        let f = flow(wire(owned: false, boot: "zz"), hub: FakeHub(owner: true))
        await f.begin()
        XCTAssertEqual(f.problem, "The controller gave a bad answer.")
        let g = BluetoothSetupFlow(connect: { throw TiltError("Bluetooth is not ready.") }, hub: FakeHub(owner: true), mine: { [] }, onboard: { _, _, _ in { _, _, _ in AsyncThrowingStream { $0.finish() } } })
        await g.begin()
        XCTAssertEqual(g.problem, "Bluetooth is not ready.")
    }
    func testTheHubsBackupsOfThisOrAGoneController() async {
        let t = Recorder(inner: DemoHub())
        await t.answer(HubApi.backups, #"{"ok":1,"b":[{"id":"ctrl1","name":"Study","when":1},{"id":"mine","name":"Kitchen","when":2},{"id":"old","name":"Den","when":3}]}"#)
        let f = flow(wire(owned: false), hub: FakeHub(owner: true, transport: t), mine: ["mine"])
        await f.begin()
        XCTAssertEqual(f.backups.map(\.id), ["ctrl1", "old"], "not one of a controller still on this phone")
        XCTAssertEqual(f.restoreFrom, "ctrl1", "its own backup is picked")
    }
    func testBackupsThatCouldNotBeReadAreSaidAndAskedForAgain() async {
        let t = Recorder(inner: DemoHub())
        await t.refuse(HubApi.backups, "The Tilt Hub did not answer.")
        let f = flow(wire(owned: false), hub: FakeHub(owner: true, transport: t))
        await f.begin()
        XCTAssertEqual(f.step, .choose)
        XCTAssertTrue(f.backups.isEmpty)
        XCTAssertEqual(f.backupsProblem, "Tilt could not ask your Tilt Hub for saved settings, so a restore is not offered.")
        await t.allow(HubApi.backups)
        await t.answer(HubApi.backups, #"{"ok":1,"b":[{"id":"old","name":"Den","when":3}]}"#)
        await f.lookForHub()
        XCTAssertNil(f.backupsProblem)
        XCTAssertEqual(f.backups.map(\.id), ["old"])
    }
    func testAPlaceNotTakenGoesBackToTheChoiceAndASecondTryFinishes() async {
        let why = "It is on your Tilt Hub, but it did not take the old controller's place in Apple Home (The hub is updating a controller). Tap Connect to the Tilt Hub to try again."
        var runs = 0
        let hub = FakeHub(owner: true)
        let f = BluetoothSetupFlow(connect: { self.wire(owned: false) }, hub: hub, mine: { [] }, onboard: { _, _, _ in
            { _, _, _ in
                runs += 1
                let fail = runs == 1
                return AsyncThrowingStream { c in
                    c.yield(.waitingOnHub); c.yield(.lettingHubIn)
                    if fail { c.finish(throwing: TiltError(why)) } else { c.yield(.done); c.finish() }
                }
            }
        }, phoneName: { "Test Phone" })
        await f.begin()
        await f.joinHub()
        XCTAssertEqual(f.step, .choose)
        XCTAssertEqual(f.problem, why)
        XCTAssertEqual(hub.added, 0)
        await f.joinHub()
        XCTAssertEqual(f.step, .done)
        XCTAssertNil(f.problem)
        XCTAssertEqual(runs, 2)
    }
    func testTheChoiceScreenSaysTheBackupsCouldNotBeRead() async {
        Keychain.save(HubWatch.recordKey, try! JSONEncoder().encode(HubRecord(id: "h1", host: "10.0.0.2", cid: "0102", owner: true)))
        defer { Keychain.delete(HubWatch.recordKey) }
        let owner = HubWatch(client: { _ in nil }, appleNodes: { nil })
        XCTAssertTrue(owner.isOwner)
        let t = Recorder(inner: DemoHub())
        await t.refuse(HubApi.backups, "The Tilt Hub did not answer.")
        let f = flow(wire(owned: false), hub: FakeHub(owner: true, transport: t))
        await Fixture.render(NavigationStack { BluetoothSetupView(flow: f) {} }.environment(AppModel()).environment(owner), settle: 0.8)
        XCTAssertEqual(f.step, .choose)
        XCTAssertNotNil(f.backupsProblem, "shown on the choice screen, with Check Again")
        var checked = 0
        await Fixture.render(Form { BackupsProblem(why: "x") { checked += 1 } })
        BackupsProblem(why: "x") { checked += 1 }.checkAgain()
        XCTAssertEqual(checked, 1)
    }
    func testAFailedJoinGoesBackToTheChoice() async {
        let f = flow(wire(owned: false), hub: FakeHub(owner: true), steps: [.gettingNetwork], fail: TiltError("The hub said no."))
        await f.begin()
        await f.joinHub()
        XCTAssertEqual(f.problem, "The hub said no.")
        XCTAssertEqual(f.step, .choose)
        XCTAssertEqual(f.hubStatus, "Getting the hub's network…")
    }
    func testJoinWithoutPairingFirstSaysWhy() async {
        let f = flow(wire(owned: false), hub: FakeHub(owner: true))
        await f.joinHub()
        XCTAssertEqual(f.problem, "The Tilt Hub is not on your Wi-Fi right now. Check it is plugged in, then try again.")
        XCTAssertEqual(f.step, .connecting, "nothing paired yet: nothing starts")
    }
    func testStepWords() {
        XCTAssertEqual(BluetoothSetupFlow.words(.restoring), "Restoring its settings…")
        XCTAssertEqual(BluetoothSetupFlow.words(.joining), "Joining the hub…")
        XCTAssertEqual(BluetoothSetupFlow.words(.waitingOnHub), "Waiting for it on the hub…")
        XCTAssertNil(BluetoothSetupFlow.words(.done))
    }
    func testTheAppsFlowConnectsThroughBleSetup() async {
        let model = AppModel()
        let ble = BleSetup(radio: { s in let r = FakeRadio(s); r.answer = { FakeBleController.answer($0) }; return r })
        ble.waits.look = .milliseconds(10)
        ble.start()
        let f = BluetoothSetupFlow(ble: ble, device: BleSetup.Found(id: UUID(), name: "Blinds"), hub: FakeHub(owner: true), model: model)
        await f.begin()
        XCTAssertNil(f.problem)
        XCTAssertEqual(f.step, .choose)
        await f.joinHub()                                         // the fake controller refuses the sealed hub step
        XCTAssertEqual(f.step, .choose)
        XCTAssertNotNil(f.problem)
        XCTAssertTrue(model.controllers.isEmpty, "nothing kept")
        await Fixture.render(NavigationStack { BluetoothSetupView(ble: BleSetup(), device: BleSetup.Found(id: UUID(), name: "B"), hub: HubWatch.shared, model: model) {} }
            .environment(model).environment(HubWatch.shared))
    }
    func testTheScreensLayOut() async {
        let model = AppModel()
        for owner in [true, false] {
            let f = flow(wire(owned: false), hub: FakeHub(owner: owner))
            await Fixture.render(NavigationStack { BluetoothSetupView(flow: f) {} }.environment(model).environment(HubWatch.shared), settle: 0.8)
            await f.joinHub()
            await Fixture.render(NavigationStack { BluetoothSetupView(flow: f) {} }.environment(model).environment(HubWatch.shared))
        }
        let bad = flow(wire(owned: true), hub: FakeHub(owner: true))
        await Fixture.render(NavigationStack { BluetoothSetupView(flow: bad) {} }.environment(model).environment(HubWatch.shared), settle: 0.8)
        await Fixture.render(ProgressWords(steps: ["a", "b"]))
    }
}

@MainActor
final class PendingTests: XCTestCase {
    override func setUp() { Launch.current.startFresh() }
    func testAPairingIsKeptUntilCleared() {
        XCTAssertNil(Pending.load("p1"))
        Pending.save("p1", Paired(cid: Data([1, 2, 3, 4, 5, 6, 7, 8]), key: SymmetricKey(size: .bits256), owner: true))
        XCTAssertEqual(Pending.load("p1")?.cid, Data([1, 2, 3, 4, 5, 6, 7, 8]))
        XCTAssertEqual(Pending.load("p1")?.owner, true)
        Pending.clear("p1")
        XCTAssertNil(Pending.load("p1"))
    }
}
