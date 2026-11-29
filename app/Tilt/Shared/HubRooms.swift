// The rooms a phone gets from the Tilt Hub it is in. The hub answers each controller's Join request for a phone it let
// in (firmware/tilt_hub/main/hub_people.h hubJoin, docs/adr/0008-the-tilt-hub-lets-people-in.md): this phone sends one
// sealed /api/join per controller it has no key for, and the key exchange (Secure.pair, unchanged) runs through it.
// HubWatch runs a sync on every hub check (6 s), so a controller that was asleep, or one added later, comes by itself.
import Foundation
import Observation

/// What came of one controller on the hub, for this phone.
enum HubRoom {
    /// In: keep it (AppModel.adopt). The host is the controller's address on the hub.
    case joined(Hello, host: String, Paired)
    /// It did not answer (asleep, or out of reach): tried again on the next check.
    case asleep(String)
    /// Its firmware is older than the hub's right to let people in.
    case needsUpdate(String)
    /// The hub or the controller said no (`why`: "full", "access", or "check" when its key did not match).
    case refused(String, why: String)

    /// A room the Blinds page names as missing, or nil once it is in.
    var gap: HubWelcome.Gap? {
        switch self {
        case .joined: nil
        case .asleep(let n): .init(name: n, why: .asleep)
        case .needsUpdate(let n): .init(name: n, why: .update)
        case .refused(let n, let why): .init(name: n, why: why == "full" ? .full : .asleep)
        }
    }
}

enum HubRooms {
    struct Sync {
        /// Per controller id, for those this phone had no key for.
        var rooms: [String: HubRoom] = [:]
        /// Controllers whose key this phone (an Owner) told the hub of (/api/have): mark the records viaHub.
        var told: [String] = []
    }
    /// One pass over the hub's list (`info.c`: for a Guest, only its controllers). `held`: the records this phone
    /// holds (a waiting request does not count: a key from the hub takes its place). An Owner also tells the hub of a
    /// key it holds that the hub did not make (made before Hub access, or over Bluetooth at setup), once (`told`: the
    /// controllers it told already).
    static func sync(hub: HubClient, info: HubInfo, held: [ControllerRecord], told: Set<String> = [], hubHost: String, owner: Bool, phoneName: String) async -> Sync {
        var out = Sync()
        let mine = held.filter { $0.waiting != true }
        for m in info.c {
            if let r = mine.first(where: { $0.id == m.id }) {
                if owner, r.viaHub != true, !told.contains(m.id), (try? await hub.have(controller: m.id, cid: r.cid)) != nil { out.told.append(m.id) }
                continue
            }
            out.rooms[m.id] = await join(m, hub: hub, hubHost: hubHost, phoneName: phoneName)
        }
        return out
    }
    /// One controller: a fresh key, its Join request through the hub, the controller's answer checked.
    static func join(_ m: HubInfo.Member, hub: HubClient, hubHost: String, phoneName: String) async -> HubRoom {
        var why: String?, answered = false
        do {
            let p = try await Secure.pair(phoneName: phoneName) { body in
                let (st, d) = try await hub.join(controller: m.id, body: body)
                answered = true
                if st != 200 { why = ((try? JSONSerialization.jsonObject(with: d)) as? [String: Any])?["why"] as? String ?? "" }
                return (st, d)
            }
            let hello = Hello(id: m.id, name: m.name, fw: m.fw, boot: "", img: nil, owned: 1, home: nil, net: "thread", hub: 1)
            return .joined(hello, host: HubApi.controller(m.id, hubHost: hubHost), Paired(cid: p.cid, key: p.key, owner: p.owner, topic: p.topic, viaHub: true))
        } catch {
            if !answered { return .asleep(m.name) }                        // the hub did not answer
            switch why {
            case nil: return .refused(m.name, why: "check")             // an answer whose check did not match: not kept
            case "update": return .needsUpdate(m.name)
            case "full", "access": return .refused(m.name, why: why!)
            default: return .asleep(m.name)
            }
        }
    }
}

/// HubWatch's part that keeps this phone's rooms in step with the hub: it runs the sync (one at a time), hands the
/// rooms that came to the app's model, and says what the Blinds page shows (HubWelcome).
@MainActor @Observable
final class HubRoomKeeper {
    /// Keep a room (AppModel.adopt: its Paired says viaHub), and drop the rooms that came through the hub.
    var adopt: (Hello, String, Paired) -> Void = { _, _, _ in }
    var dropHubRooms: () -> Void = {}
    /// The rooms this phone holds: the app's own list, as it publishes it for the widget.
    var held: () -> [ControllerRecord] = { TiltActions.records() }
    /// The controllers the hub lists for this phone (nil: not read yet).
    private(set) var listed: [String]?
    /// Rooms the last sync could not get, by name.
    private(set) var gaps: [HubWelcome.Gap] = []
    /// What the Blinds page says now.
    private(set) var welcome: HubWelcome?
    /// This phone is in the hub (a run since the last reset), and as an Owner.
    private(set) var inHub = false
    private(set) var owner = false
    /// The empty "Add a New Device" card (HubWelcome.showsAddCard).
    var showsAddCard: Bool { HubWelcome.showsAddCard(inHub: inHub, owner: owner, listed: listed) }
    /// The app's model: keep a room, and drop the rooms that came through the hub.
    func attach(adopt: @escaping (Hello, String, Paired) -> Void, drop: @escaping () -> Void) { self.adopt = adopt; dropHubRooms = drop }
    private var busy = false
    private let defaults: UserDefaults
    private let now: () -> Date
    init(defaults: UserDefaults = .standard, now: @escaping () -> Date = Date.init) { self.defaults = defaults; self.now = now }

    /// After a good hub check, for a phone that is in.
    func run(hub: HubClient, info: HubInfo, hubId: String, hubHost: String, owner: Bool, phoneName: String) async {
        listed = info.c.map(\.id)
        inHub = true; self.owner = owner
        if welcome == nil, !busy { say(hubId: hubId, owner: owner) }   // "Getting your blinds…" while the first ones come
        if !busy {
            busy = true
            let toldKey = "hub.told.\(hubId)"           // the Owner's own keys this phone told the hub of (/api/have)
            let told = Set(defaults.stringArray(forKey: toldKey) ?? [])
            let s = await HubRooms.sync(hub: hub, info: info, held: held(), told: told, hubHost: hubHost, owner: owner, phoneName: phoneName)
            for r in s.rooms.values { if case let .joined(h, host, p) = r { adopt(h, host, p) } }
            if !s.told.isEmpty { defaults.set(Array(told.union(s.told)).sorted(), forKey: toldKey) }
            gaps = info.c.compactMap { s.rooms[$0.id]?.gap }
            busy = false
        }
        say(hubId: hubId, owner: owner)
    }
    private func say(hubId: String, owner: Bool) {
        let key = "hub.welcomed.\(hubId)"
        let at = defaults.object(forKey: key) as? Date
        welcome = HubWelcome.of(inHub: true, owner: owner, listed: listed, held: Set(held().filter { $0.waiting != true }.map(\.id)), gaps: gaps, welcomedAt: at, now: now())
        if welcome == .youAreIn, at == nil { defaults.set(now(), forKey: key) }
    }
    /// The hub forgot this phone: the rooms that came through it go, with the one hub notice (not one per room).
    func forgotten() { dropHubRooms(); reset() }
    func reset() { listed = nil; gaps = []; welcome = nil; inHub = false; owner = false }
    /// A room that came through the hub, answering "not paired", that the hub no longer lists for this phone: removed
    /// on purpose (a room unticked), so it goes without a notice.
    func dropsQuietly(_ r: ControllerRecord) -> Bool { r.viaHub == true && listed.map { !$0.contains(r.id) } == true }
}
