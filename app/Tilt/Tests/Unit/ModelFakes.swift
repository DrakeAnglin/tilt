// Fakes for the model tests (issue #248): a controller or Tilt Hub that answers commands, the controller's half of
// Pairing, iCloud, and the phone's notices. No network, no iCloud account, no notification center.
import CloudKit
import CryptoKit
import Foundation
import UserNotifications
import XCTest
@testable import Tilt

func json(_ o: Any) -> Data { try! JSONSerialization.data(withJSONObject: o) }

/// A controller or hub transport: each command's path (before "?") has an answer; every command sent is kept.
final class FakeTransport: ControllerTransport, @unchecked Sendable {
    private let lock = NSLock()
    private var routes: [String: (String) throws -> Data] = [:]
    private var _sent: [String] = [], _moved: [String] = []
    var sent: [String] { lock.withLock { _sent } }
    var moved: [String] { lock.withLock { _moved } }
    /// Answer `path` (a command's path, without "?"); the closure gets the whole command.
    func on(_ path: String, _ answer: @escaping (String) throws -> Data) { lock.withLock { routes[path] = answer } }
    func on(_ path: String, _ answer: Any) { on(path) { _ in json(answer) } }
    func fail(_ path: String, _ error: Error) { on(path) { _ in throw error } }
    func call(_ command: String) async throws -> Data {
        let path = String(command.split(separator: "?").first ?? "")
        let route = lock.withLock { _sent.append(command); return routes[path] }
        guard let route else { throw TiltError("no answer for \(path)") }
        return try route(command)
    }
    func move(to host: String) async { lock.withLock { _moved.append(host) } }
    var host: String { "fake" }
}

/// A controller's state answer (Api.state), with what the poll rules read.
func stateAnswer(name: String = "Den", me: Int = 1, asks: Int = 0, topic: String? = nil, hkey: Int? = nil, mv: Int = -1,
                 st: String = "battery", pct: Int = 80, v: String = "2.2.0") -> [String: Any] {
    var s: [String: Any] = ["v": v, "name": name, "batt": ["v": 3.9, "pct": pct, "st": st, "low": 0], "closeUp": 0, "sync": 0, "mv": mv,
                            "me": me, "asks": asks,
                            "b": [["name": "Blind 1", "hid": 0, "pres": 1, "seen": 1, "cal": 1, "tilt": 0, "tgt": 0, "mov": 0, "q": 0,
                                   "fav": 0, "ang": 0, "last": "ok"]]]
    if let topic { s["topic"] = topic }
    if let hkey { s["hkey"] = hkey }
    return s
}
/// One person in a People list.
func person(_ cid: String, name: String = "Pat", owner: Int = 0, me: Int = 0, wait: Int = 0) -> [String: Any] {
    ["cid": cid, "name": name, "owner": owner, "me": me, "wait": wait, "code": "1234"]
}
/// A hub's /api/info answer.
func hubInfoAnswer(topic: String? = nil, home: Int = 0, homes: [[String: Any]] = [], c: [[String: Any]] = [],
                   new: [[String: Any]] = []) -> [String: Any] {
    var i: [String: Any] = ["ok": 1, "fw": "0.3.5", "up": 10, "ip": "10.0.0.2", "wifi": -50, "ch": 15, "home": home, "homes": homes,
                            "c": c, "new": new]
    if let topic { i["topic"] = topic }
    return i
}
/// One controller in a hub's /api/info.
func hubMember(_ id: String, own: Int = 1, hubCid: String? = nil) -> [String: Any] {
    var m: [String: Any] = ["id": id, "name": "Room \(id)", "fw": "2.2.0", "key": 2, "seenS": 4, "pct": 80, "low": 0, "rssi": -50, "lqi": 3,
                            "ota": 0, "otaPct": 0, "own": own]
    if let hubCid { m["hubCid"] = hubCid }
    return m
}

/// The controller's (or hub's) half of Pairing: answers this phone's request as sec.h does, and keeps the key it made.
final class FakePairing: @unchecked Sendable {
    private let lock = NSLock()
    private var _key: SymmetricKey?
    private var _paths: [String] = []
    var key: SymmetricKey? { lock.withLock { _key } }
    var paths: [String] { lock.withLock { _paths } }
    var salt = Data(), owner = 0, wait = 0, topic = "", blindName = "", cid = "0102030405060708"
    /// The Send for Secure: hello and Pairing (any other path: 404).
    var hello: [String: Any] = ["id": "c1", "name": "Den", "fw": "2.2.0", "boot": "00000001", "owned": 1]
    lazy var send: Secure.Send = { [self] _, path, body in
        lock.withLock { _paths.append(path) }
        if path == "/x/hello" { return (200, json(hello)) }
        guard let body, let j = try? JSONSerialization.jsonObject(with: body) as? [String: String],
              let phone = j["pub"].flatMap({ Data(base64Encoded: $0) }) else { return (404, Data()) }
        let mine = P256.KeyAgreement.PrivateKey()
        let shared = try mine.sharedSecretFromKeyAgreement(with: P256.KeyAgreement.PublicKey(x963Representation: phone))
        let pub = mine.publicKey.x963Representation
        let (k, check) = Secure.pairingKey(shared: shared.withUnsafeBytes { Data($0) }, phone: phone, controller: pub, salt: salt)
        lock.withLock { _key = k }
        let mac = Data(HMAC<SHA256>.authenticationCode(for: Data("confirm".utf8), using: check)).prefix(8).hex
        return (200, json(["pub": pub.base64EncodedString(), "cid": cid, "check": mac, "owner": owner, "wait": wait, "topic": topic,
                           "blindName": blindName]))
    }
}

/// iCloud's public database, in memory. `failing`: every call throws.
final class FakeCloud: CloudDatabase, @unchecked Sendable {
    var records: [String: CKRecord] = [:]
    var subscriptions: [String: CKSubscription] = [:]
    var deletedSubscriptions: [String] = []
    var failing = false
    /// Subscription saves that fail before one works (iCloud that does not know the record type yet).
    var subscriptionFailures = 0
    var status = CKAccountStatus.available
    private struct Down: Error {}
    func save(_ record: CKRecord) async throws -> CKRecord {
        if failing { throw Down() }
        records[record.recordID.recordName] = record; return record
    }
    func deleteRecord(withID id: CKRecord.ID) async throws -> CKRecord.ID {
        if failing { throw Down() }
        records[id.recordName] = nil; return id
    }
    func record(for id: CKRecord.ID) async throws -> CKRecord {
        guard !failing, let r = records[id.recordName] else { throw Down() }
        return r
    }
    func save(_ subscription: CKSubscription) async throws -> CKSubscription {
        if failing { throw Down() }
        if subscriptionFailures > 0 { subscriptionFailures -= 1; throw Down() }
        subscriptions[subscription.subscriptionID] = subscription; return subscription
    }
    func deleteSubscription(withID id: CKSubscription.ID) async throws -> CKSubscription.ID {
        deletedSubscriptions.append(id); subscriptions[id] = nil; return id
    }
    /// For Cloud.account.
    func accountStatus() async throws -> CKAccountStatus {
        if failing { throw Down() }
        return status
    }
}

/// The notices the phone posts, kept in place of the notification center (and no permission asked).
final class NoticeLog: @unchecked Sendable {
    private let lock = NSLock()
    private var _posted: [UNNotificationRequest] = [], _asked = 0
    var posted: [UNNotificationRequest] { lock.withLock { _posted } }
    var asked: Int { lock.withLock { _asked } }
    private let post = Notices.post, ask = Notices.askPermission
    init() {
        Notices.post = { [weak self] r in self?.lock.withLock { self?._posted.append(r) } }
        Notices.askPermission = { [weak self] in self?.lock.withLock { self?._asked += 1 } }
    }
    func restore() { Notices.post = post; Notices.askPermission = ask }
    var ids: [String] { posted.map(\.identifier) }
}

/// Wait (up to `seconds`) until `done` is true; fails the test if it never is.
@MainActor
func eventually(_ what: String = "", seconds: Double = 5, file: StaticString = #filePath, line: UInt = #line, _ done: () -> Bool) async {
    let end = Date().addingTimeInterval(seconds)
    while !done() {
        if Date() > end { XCTFail("timed out waiting: \(what)", file: file, line: line); return }
        try? await Task.sleep(for: .milliseconds(20))
    }
}
/// Let tasks already started run a little.
func settle(_ ms: Int = 100) async { try? await Task.sleep(for: .milliseconds(ms)) }
