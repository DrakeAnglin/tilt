// What the app, Siri and the widget all need: the saved controllers, their keys, and the open / close actions.
import AppIntents
import CryptoKit
import Foundation
import Security
import WidgetKit

struct BlindState: Decodable, Equatable {
    let name: String
    let hid: Int, pres: Int, seen: Int, cal: Int
    let tilt: Double?, tgt: Double?
    let mov: Int, q: Int, fav: Int
    let ang: Double?
    let last: String
    /// 1: its sensor sends analog, never burned to PWM with the sensor bench tool (nil: PWM, an empty port, or firmware
    /// older than #256). The firmware's side is wire.h blindStateJson.
    var an: Int? = nil
    var analogSensor: Bool { an == 1 }
    /// 0: a Port the board does not have (a v3 board with its end section sawn off). Nil: it is there (the firmware sends
    /// "there" only for a missing Port, and firmware older than #386 never). The firmware's side is wire.h blindStateJson.
    var there: Int? = nil
    var portThere: Bool { there != 0 }
    /// A Port the board has, checked, with nothing plugged in.
    var emptyPort: Bool { portThere && seen == 1 && pres == 0 }
    /// Shown in the app: not hidden, on the board, and not an empty port.
    var listed: Bool { hid == 0 && portThere && !emptyPort }
    var ready: Bool { listed && cal == 1 }
    /// The last move ran the motor but the sensor saw no turn.
    var stuck: Bool { last.hasPrefix("blocked") && mov == 0 && q == 0 }
    var moving: Bool { mov == 1 || q == 1 }
}
struct ControllerState: Decodable, Equatable {
    struct Battery: Decodable, Equatable {
        let v: Double; let pct: Int; let st: String; let low: Int
        /// Power source: 0 battery, 1 solar, 2 USB, 3 input power but not sure which (nil: an older controller).
        var src: Int? = nil
    }
    let v: String, name: String
    let batt: Battery
    let closeUp: Int, sync: Int, mv: Int
    let hk: Int?
    /// Phones that asked to join and wait for an owner.
    let asks: Int?
    /// 1: the controller knows which key is the Tilt Hub's (only then it trusts the hub's messages).
    let hkey: Int?
    /// 1 if this phone is an owner of the controller, 0 if a Guest.
    let me: Int?
    /// 1 while a gentle (slow, over minutes) move is under way.
    let gentle: Int?
    /// The controller's name in iCloud notices (see Cloud.swift).
    let topic: String?
    let b: [BlindState]
}

extension ControllerState {
    /// The room page's blinds, by Port: the listed ones (BlindState.listed).
    var roomBlinds: [(port: Int, blind: BlindState)] { b.enumerated().filter { $0.element.listed }.map { ($0.offset, $0.element) } }
    /// The empty Ports the room page mentions: not hidden, nothing plugged in. A Port the board does not have is not one.
    var emptyPorts: Int { b.filter { $0.hid == 0 && $0.emptyPort }.count }
    /// The blinds the Schedule and Scene editors offer, by Port: not hidden and on the board (an empty Port too: a
    /// Schedule or Scene may cover a blind plugged in later).
    var pickBlinds: [(port: Int, blind: BlindState)] { b.enumerated().filter { $0.element.hid == 0 && $0.element.portThere }.map { ($0.offset, $0.element) } }
    /// Its Ports as /api/s tells them: how many, and which the board has.
    var portLimits: ControllerLimits {
        ControllerLimits(ports: b.count, slots: ControllerLimits.fallback.slots, there: b.indices.reduce(0) { b[$1].portThere ? $0 | 1 << $1 : $0 })
    }
}

/// Saved on the phone (not secret). The key itself is in the Keychain under `id`.
struct ControllerRecord: Codable, Identifiable, Equatable {
    var id: String          // the controller's own id
    var name: String
    var host: String
    var cid: String         // this phone's id on that controller
    var owner: Bool
    /// Asked to join, not let in yet; `code` is what both phones show.
    var waiting: Bool?
    var code: String?
    var topic: String?
    /// The Tilt Hub made this key (it let this phone in here: HubRooms), or knows of it (/api/have). Nil in a record
    /// saved by an older build, or for a key the hub has not been told of.
    var viaHub: Bool? = nil
}

/// This iPhone's link to the Tilt Hub (saved; its key is in the Keychain as "hub-<id>"). `request` nil: this iPhone is in.
struct HubRecord: Equatable {
    var id: String, host: String, cid: String, owner: Bool
    var request: JoinRequest? = nil, topic: String? = nil
}

/// Saved in the shape every build has used, flat `waiting` and `code`: a record saved by an older build opens as it is,
/// and an older build still opens one saved by this one (it needs `waiting`, so that is always written).
/// In an extension, so the struct keeps its memberwise init.
extension HubRecord: Codable {
    private enum Keys: String, CodingKey { case id, host, cid, owner, waiting, code, topic }
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: Keys.self)
        id = try c.decode(String.self, forKey: .id); host = try c.decode(String.self, forKey: .host)
        cid = try c.decode(String.self, forKey: .cid); owner = try c.decode(Bool.self, forKey: .owner)
        // No `waiting`: in. A record that does not open makes the app forget its hub.
        let waiting = try c.decodeIfPresent(Bool.self, forKey: .waiting) ?? false
        request = waiting ? JoinRequest(code: try c.decodeIfPresent(String.self, forKey: .code) ?? "") : nil
        topic = try c.decodeIfPresent(String.self, forKey: .topic)
    }
    func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: Keys.self)
        try c.encode(id, forKey: .id); try c.encode(host, forKey: .host); try c.encode(cid, forKey: .cid); try c.encode(owner, forKey: .owner)
        try c.encode(request != nil, forKey: .waiting)
        if let code = request?.code, !code.isEmpty { try c.encode(code, forKey: .code) }
        try c.encodeIfPresent(topic, forKey: .topic)
    }
}

/// Where the keys are kept, by account name: the system Keychain in the app, an in-memory one in the tests.
/// Static, like the Keychain itself: one per program.
protocol KeyStore {
    static func save(_ account: String, _ data: Data)
    static func load(_ account: String) -> Data?
    static func delete(_ account: String)
}
/// The keys, for every caller. `store` is the system Keychain except in tests.
enum Keychain {
    nonisolated(unsafe) static var store: any KeyStore.Type = SystemKeychain.self
    static func save(_ account: String, _ data: Data) { store.save(account, data) }
    static func load(_ account: String) -> Data? { store.load(account) }
    static func delete(_ account: String) { store.delete(account) }
}
/// Keys only in memory, gone when the program ends (tests).
enum MemoryKeychain: KeyStore {
    private static let lock = NSLock()
    nonisolated(unsafe) private static var items: [String: Data] = [:]
    static func save(_ account: String, _ data: Data) { lock.lock(); items[account] = data; lock.unlock() }
    static func load(_ account: String) -> Data? { lock.lock(); defer { lock.unlock() }; return items[account] }
    static func delete(_ account: String) { lock.lock(); items[account] = nil; lock.unlock() }
}
/// The system Keychain, on this device only.
enum SystemKeychain: KeyStore {
    private static let service = "app.tilt.blinds.keys"
    static func save(_ account: String, _ data: Data) {
        delete(account)
        SecItemAdd([kSecClass: kSecClassGenericPassword, kSecAttrService: service, kSecAttrAccount: account, kSecValueData: data,
                    kSecAttrAccessible: kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly] as CFDictionary, nil)
    }
    static func load(_ account: String) -> Data? {
        var out: CFTypeRef?
        let q = [kSecClass: kSecClassGenericPassword, kSecAttrService: service, kSecAttrAccount: account, kSecReturnData: true, kSecMatchLimit: kSecMatchLimitOne] as CFDictionary
        return SecItemCopyMatching(q, &out) == errSecSuccess ? out as? Data : nil
    }
    static func delete(_ account: String) {
        SecItemDelete([kSecClass: kSecClassGenericPassword, kSecAttrService: service, kSecAttrAccount: account] as CFDictionary)
    }
}

/// Talks to the paired controllers without the app's screens (Siri and the widget run these in the background).
enum TiltActions {
    /// The app keeps a copy of its controller list in the Keychain, where the widget can read it.
    static func publish(_ records: [ControllerRecord]) {
        if let d = try? JSONEncoder().encode(records) { Keychain.save("records", d) }
    }
    static func records() -> [ControllerRecord] {
        let d = Keychain.load("records") ?? UserDefaults.standard.data(forKey: Prefs.controllers)
        return d.flatMap { try? JSONDecoder().decode([ControllerRecord].self, from: $0) } ?? []
    }
    /// A client for every controller this phone may use (for Siri, the widget and background checks).
    static func clients() -> [(ControllerRecord, ControllerClient)] {
        records().filter { $0.waiting != true }.compactMap { r in Keychain.load(r.id).map { (r, ControllerClient.make(record: r, key: SymmetricKey(data: $0))) } }
    }
    /// Do one thing on every controller. Throws if none could be reached.
    static func all(_ action: (ControllerClient) async throws -> Void) async throws {
        var reached = 0
        for (_, client) in clients() { if (try? await action(client)) != nil { reached += 1 } }
        if reached == 0 { throw TiltError("Tilt could not reach your blinds. Is this iPhone on your home Wi-Fi?") }
        reloadWidgets()
    }
    /// Shows the new positions on the widget; tests count the calls instead of calling WidgetKit.
    nonisolated(unsafe) static var reloadWidgets: () -> Void = { WidgetCenter.shared.reloadAllTimelines() }
    /// One line for a room, for the widget.
    static func words(_ s: ControllerState) -> String { TiltWords.short(s) }
}

struct OpenBlindsIntent: AppIntent {
    static var title: LocalizedStringResource = "Open Blinds"
    static var description = IntentDescription("Opens all your blinds (slats level).")
    func perform() async throws -> some IntentResult { try await TiltActions.all { try await $0.goAll(to: "open") }; return .result() }
}
struct CloseBlindsIntent: AppIntent {
    static var title: LocalizedStringResource = "Close Blinds"
    static var description = IntentDescription("Closes all your blinds.")
    func perform() async throws -> some IntentResult { try await TiltActions.all { try await $0.goAll(to: "close") }; return .result() }
}

extension ControllerRecord {
    /// The record for a controller this phone just paired with (AppModel.adopt): waiting with its code, or in; viaHub
    /// when the Tilt Hub let it in there.
    init(adopting h: Hello, host: String, paired p: Paired) {
        self.init(id: h.id, name: h.name, host: host, cid: p.cid.hex, owner: p.owner, waiting: p.waiting ? true : nil, code: p.waiting ? p.code : nil,
                  topic: p.topic.isEmpty ? nil : p.topic, viaHub: p.viaHub ? true : nil)
    }
    /// Through a Tilt Hub the address is "<hub>/c/<controller id>".
    static let hubPath = "/c/"
    var onHub: Bool { host.contains(Self.hubPath) }
}
