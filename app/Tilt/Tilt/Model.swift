// What the app knows: the paired controllers, their live state, and where the keys are kept (the Keychain).
import CryptoKit
import Foundation
import Observation
import Security
import UIKit


@MainActor @Observable
final class Controller: Identifiable {
    var record: ControllerRecord
    var state: ControllerState?
    var online = false
    /// When the controller last answered. Kept on the phone, so the app can say "last seen 2 hours ago".
    var lastSeen: Date?
    private var seenSaved = Date.distantPast
    enum Reach: Equatable { case online, asleep, unreachable }
    /// Online: answering. Asleep: not answering, but on battery and seen in the last 15 minutes, so most likely dozing.
    /// Unreachable: this iPhone is not on the home Wi-Fi, or the hub has not heard from it.
    var reach: Reach {
        if online { return .online }
        guard let t = lastSeen, state?.batt.charging == false, Date().timeIntervalSince(t) < 15 * 60 else { return .unreachable }
        return .asleep
    }
    /// One line for the room when it is not answering.
    var awayLine: String { TiltWords.away(lastSeen: lastSeen) }
    var lastError: String?
    /// Read the controller more often (a setup screen is watching the sensor).
    var boost = false
    /// Phones that asked to join this controller (this phone is an owner).
    var requests: [PhoneKey] = []
    /// This phone asked to join and an owner said no.
    var denied = false
    /// An owner removed this phone from the controller.
    var removed = false
    /// The saved record changed (approved): the model saves it.
    var changed: (() -> Void)?
    let client: ControllerClient
    private var task: Task<Void, Never>?
    /// The wait between two asks: pull to refresh ends it early (Shared/PollGate.swift).
    private let gate = PollGate()
    nonisolated var id: String { _id }
    private let _id: String

    /// The Tilt Hub this phone is on (its own key on a controller is let in, and left out of the People list).
    let hub: HubWatch

    convenience init(record: ControllerRecord, key: SymmetricKey, hub: HubWatch? = nil) {
        self.init(record: record, client: .make(record: record, key: key), hub: hub)
    }
    /// With a client of its own (a test's fake controller).
    init(record: ControllerRecord, client: ControllerClient, hub: HubWatch? = nil) {
        self.record = record
        _id = record.id
        self.client = client
        self.hub = hub ?? .shared
        lastSeen = UserDefaults.standard.object(forKey: Prefs.lastSeen(record.id)) as? Date
    }

    func start() {
        guard task == nil else { return }
        gate.begin()
        task = Task { [weak self] in
            var memory = ControllerPoll.Memory()
            while !Task.isCancelled {
                guard let self else { return }
                let answer: ControllerPoll.Answer
                do { answer = .state(try await self.client.state()) }
                catch LinkProblem.waiting { answer = .waiting }
                catch LinkProblem.notPaired { answer = .notPaired }
                catch { answer = .failed }
                let o = ControllerPoll.reconcile(answer, record: self.record, memory: memory, asked: self.asked,
                                                 moving: (self.state?.mv ?? -1) >= 0, boost: self.boost, nameOwed: NameOwed.ids.contains(self.id))
                memory = o.memory
                if o.record != self.record { self.record = o.record }
                if let on = o.online { self.online = on }
                if case .state(let s) = answer, s != self.state { self.state = s }
                if o.answered { self.noteSeen() }
                for e in o.effects { await self.apply(e) }
                self.gate.answered()
                switch o.next {
                case .after(let gap): await self.gate.wait(gap)
                case .denied: self.denied = true; self.gate.end(); return
                case .removed: self.removed = true; self.gate.end(); self.changed?(); return      // an Owner removed this phone
                }
            }
        }
    }
    /// What the poll rules asked for (ControllerPoll.Effect), done.
    private func apply(_ e: ControllerPoll.Effect) async {
        switch e {
        case .saveRecord: changed?()
        case .clearJoin(let cid): Task { await Cloud.clearJoin(cid: cid) }
        case .watch(let t): await Cloud.watch(topic: t)
        case .unwatch(let t): await Cloud.unwatch(topic: t)
        case .loadRequests: await loadRequests()
        case .admitHub:
            // May run alongside a setup's own admitHub: harmless, a request already let in is not let in again.
            if let h = try? hub.client() { _ = await h.admitHub(on: client, controllerId: id) }
        case .batteryNotice(let name, let reading): BatteryAlerts.check(id: id, name: name, reading: reading)
        case .tellName:
            let client = client, cid = record.cid, name = AppModel.myName
            await NameOwed.tell(id) { try await client.rename(cid: cid, to: name) }
        }
    }
    func stop() { task?.cancel(); task = nil; gate.end() }
    /// Pull to refresh: ask now instead of after the wait, and return when the answer (or miss) is in.
    func refresh() async { await gate.now(limit: Refresh.limit) }
    private func noteSeen() {
        lastSeen = Date()
        if Date().timeIntervalSince(seenSaved) > 60 { seenSaved = Date(); UserDefaults.standard.set(lastSeen, forKey: Prefs.lastSeen(id)) }
    }

    /// Requests the controller listed last, the hub's own included (so a hub request still open does not reload every poll).
    private var asked = 0
    func loadRequests() async {
        guard let people = try? await client.people() else { return }
        var asks = people.filter { $0.wait == 1 }
        asked = asks.count
        // The Tilt Hub asks to join each of its controllers (to move the blinds for Apple Home). The hub tells this
        // app which request is its own (by its key, not its name): an owner lets exactly that one in, unseen.
        if record.onHub, !asks.isEmpty, let h = try? hub.client() {
            let hubCid = record.owner ? await h.admitHub(on: client, controllerId: id).hubCid : await h.hubCid(for: id)
            if let hubCid { asks.removeAll { $0.cid == hubCid } }
        }
        requests = asks
    }
    /// The people on this controller as the person sees them (People.shown: the hub's own key left out, this phone
    /// first). Notes when this phone's role changed (an owner made it a Guest, or the other way round).
    func people() async throws -> [PhoneKey] {
        let hubCid = record.onHub ? await hub.hubCid(for: id) : nil
        let list = People.shown(try await client.people(), hubCid: hubCid)
        if let me = list.first(where: { $0.me == 1 }), (me.owner == 1) != record.owner { record.owner = me.owner == 1; changed?() }
        return list
    }
    /// Let a phone that asked to join in (as an owner or a Guest), or turn it down.
    func answer(_ r: PhoneKey, approve: Bool, owner: Bool = false) async {
        do { try await client.approve(cid: r.cid, approve, owner: owner) } catch { lastError = error.localizedDescription }
        await loadRequests()
    }

    /// The controller's firmware is older than this version of the app needs.
    var needsUpdate: Bool { state.map { Api.tooOld($0.v) } ?? false }

    /// Do something on the controller; on failure remember the reason so the screen can show it.
    func run(_ action: @escaping @Sendable (ControllerClient) async throws -> Void) {
        let client = client
        Task {
            do { try await action(client) } catch { lastError = error.localizedDescription }
        }
    }
    func go(blind: Int, tilt: Int) { run { try await $0.go(blind: blind, tilt: tilt) } }
    func go(blind: Int, to word: String) { run { try await $0.go(blind: blind, to: word) } }
    /// `gently`: take this many minutes instead of going straight there.
    func goAll(to word: String, gently minutes: Int = 0) { run { try await $0.goAll(to: word, gently: minutes) } }
    /// Every blind that is set up, to one position.
    func goAll(tilt: Int) { for (i, b) in (state?.b ?? []).enumerated() where b.ready { go(blind: i, tilt: tilt) } }
    func stopAll() { run { try await $0.stop() } }
    /// Hold-to-turn: one short push; send again within half a second to keep turning.
    func jog(blind: Int, dir: Int, percent: Int) { let client = client; Task { await client.jog(blind: blind, dir: dir, percent: percent) } }
}

@MainActor @Observable
final class AppModel {
    var controllers: [Controller] = []
    /// Controllers this phone asked to join, until an owner answers.
    var waiting: [Controller] = []
    /// Something the person should be told once.
    var notice: String?
    private let defaultsKey = Prefs.controllers

    /// The name other people see for this person. It comes from Sign in with Apple or is typed once (iOS does not tell
    /// apps who owns the phone), and follows the person to their other devices through iCloud.
    static var savedName: String? {
        let n = UserDefaults.standard.string(forKey: Prefs.myName) ?? (Launch.current.testRun ? nil : NSUbiquitousKeyValueStore.default.string(forKey: Prefs.myName))
        return n.flatMap { $0.isEmpty || $0 == UIDevice.current.name || $0 == "iPhone" ? nil : $0 }      // a device name is not a person's name
    }
    /// Always fitted to what a controller and the Tilt Hub keep (NameRule.phoneBytes), so Pairing, the join notice and
    /// the People list all carry the same name.
    static var myName: String {
        get { NameRule.fit(savedName ?? UIDevice.current.name, bytes: NameRule.phoneBytes) }
        set {
            let n = NameRule.fit(newValue.trimmingCharacters(in: .whitespaces), bytes: NameRule.phoneBytes)
            UserDefaults.standard.set(n, forKey: Prefs.myName)
            NSUbiquitousKeyValueStore.default.set(n, forKey: Prefs.myName)
        }
    }
    /// Change the name, here, on every controller this phone is on and on the Tilt Hub.
    func rename(to name: String) {
        let n = NameRule.fit(name.trimmingCharacters(in: .whitespaces), bytes: NameRule.phoneBytes)
        guard !n.isEmpty else { return }
        AppModel.myName = n
        // One that does not answer is sent the name again when it next does (NameOwed).
        for c in controllers { let client = c.client, cid = c.record.cid; Task { await NameOwed.tell(c.id) { try await client.rename(cid: cid, to: n) } } }
        if hub.status == .connected, let r = hub.record, let h = try? hub.client() { Task { await NameOwed.tell(r.id) { try await h.rename(to: n) } } }   // an old hub says no: ignored
    }

    /// The Tilt Hub, how a controller is asked over HTTP (hello and Pairing), and the client for a saved controller.
    /// The real ones by default; a test gives fakes.
    private let hub: HubWatch
    private let send: Secure.Send
    private let makeClient: (ControllerRecord, SymmetricKey) -> ControllerClient

    init(hub: HubWatch? = nil, send: @escaping Secure.Send = Secure.send,
         client: @escaping (ControllerRecord, SymmetricKey) -> ControllerClient = { ControllerClient.make(record: $0, key: $1) }) {
        self.hub = hub ?? .shared; self.send = send; makeClient = client
        let saved = (UserDefaults.standard.data(forKey: defaultsKey)).flatMap { try? JSONDecoder().decode([ControllerRecord].self, from: $0) } ?? []
        for r in saved { if let k = Keychain.load(r.id) { keep(Controller(record: r, client: makeClient(r, SymmetricKey(data: k)), hub: self.hub)) } }
        TiltActions.publish(controllers.map(\.record))
        // The rooms the Tilt Hub gives this phone (HubRoomKeeper), and those that go when the hub forgets it.
        self.hub.rooms.attach(adopt: { [weak self] in self?.adopt($0, host: $1, paired: $2) }, drop: { [weak self] in self?.controllers.filter { $0.record.viaHub == true }.forEach { self?.remove($0) } })
    }
    private func keep(_ c: Controller) {
        if c.record.waiting == true { waiting.append(c) } else { controllers.append(c) }
        c.changed = { [weak self, weak c] in
            guard let self, let c else { return }
            // A room the hub no longer lists for this phone (unticked) goes quietly.
            if c.removed { self.notice = self.hub.rooms.dropsQuietly(c.record) ? nil : TiltWords.roomGone(c.record.name); self.remove(c); return }
            if c.record.waiting != true, let i = self.waiting.firstIndex(where: { $0.id == c.id }) { self.waiting.remove(at: i); self.controllers.append(c) }
            self.save()
        }
    }
    private func save() {
        UserDefaults.standard.set(try? JSONEncoder().encode((controllers + waiting).map(\.record)), forKey: defaultsKey)
        TiltActions.publish(controllers.map(\.record))          // for the widget and Siri
    }
    func startAll() {
        (controllers + waiting).forEach { $0.start() }
        if !Launch.current.testRun { Task { await FirmwareUpdates.shared.check() } }      // a test run asks nothing of the network
        // Away from home too: did an owner remove this phone? (The owner's phone leaves a note in iCloud.)
        for c in controllers where c.record.host != Demo.host {
            guard let k = Keychain.load(c.id) else { continue }
            Task { if await Cloud.gone(cid: c.record.cid, key: SymmetricKey(data: k)) { c.removed = true; c.changed?() } }
        }
    }
    func stopAll() { (controllers + waiting).forEach { $0.stop() } }
    /// Pull to refresh, the same on every page: every controller (the waiting ones too), the Tilt Hub and the Scenes.
    func refresh() async {
        let cs = controllers
        await Refresh.all(parts: (cs + waiting).map { c in { await c.refresh() } } + [{ await self.hub.refresh() }, { await SceneStore.shared.load(cs) }])
    }

    /// Ask the controller at `host` (through the Tilt Hub) to let this phone join. A new one, with no owner yet, takes
    /// its first owner over Bluetooth only (BluetoothSetup), so it is not added from here.
    func add(host: String) async throws {
        let h = try await Secure.hello(host, via: send)
        guard h.owned == 1 else { throw TiltError("This controller has no owner yet: add it over Bluetooth instead.") }
        adopt(h, host: host, paired: try await Secure.pair(host: host, phoneName: AppModel.myName, how: .ask, via: send))
    }
    /// Add the demo room: a pretend controller for trying the app without one.
    func addDemo() {
        guard !controllers.contains(where: { $0.id == Demo.id }) else { return }
        let key = Data(repeating: 7, count: 32)                 // never sent anywhere: the demo answers inside the app
        let rec = ControllerRecord(id: Demo.id, name: "Living Room (Demo)", host: Demo.host, cid: "demo", owner: true)
        Keychain.save(Demo.id, key)
        let c = Controller(record: rec, client: makeClient(rec, SymmetricKey(data: key)), hub: hub)
        keep(c)
        save()
        c.start()
        Task { await SceneStore.shared.load(controllers) }      // the demo room keeps two sample Scenes, like a controller would
    }
    var hasDemo: Bool { controllers.contains { $0.id == Demo.id } }
    /// Where this phone's request to join controller `id` stands.
    func joinProgress(_ id: String) -> JoinProgress {
        JoinProgress.of(id: id, joined: controllers.map(\.record), waiting: waiting.map(\.record), denied: Set(waiting.filter(\.denied).map(\.id)))
    }
    /// No owner is left to approve: start getting in by turning a blind's wand. Returns the blind to turn.
    func recover(host: String) async throws -> String {
        let h = try await Secure.hello(host, via: send)
        let p = try await Secure.pair(host: host, phoneName: AppModel.myName, how: .recover, via: send)
        adopt(h, host: host, paired: p)
        return p.blindName
    }
    /// Keep a controller this phone just paired with (through the hub or Bluetooth setup).
    func adopt(_ h: Hello, host: String, paired p: Paired) {
        if let old = (controllers + waiting).first(where: { $0.id == h.id }) { remove(old) }
        let rec = ControllerRecord(adopting: h, host: host, paired: p)
        if p.waiting { Task { await Cloud.postJoin(topic: p.topic, cid: rec.cid, who: AppModel.myName, room: h.name) } }
        Keychain.save(h.id, p.key.withUnsafeBytes { Data($0) })
        let c = Controller(record: rec, client: makeClient(rec, p.key), hub: hub)
        keep(c)
        save()
        c.start()
        BatteryAlerts.askPermission()
    }
    /// Controllers move when the router hands out a new address: follow them by their id.
    func noteFound(_ list: [FoundController]) {
        var changed = false
        for f in list {
            guard let c = (controllers + waiting).first(where: { $0.id == f.id }), c.record.host != f.host else { continue }
            c.record.host = f.host
            Task { await c.client.transport.move(to: f.host) }
            changed = true
        }
        if changed { save() }
    }
    /// Start over on this iPhone: every room, its key and any unfinished setup is removed (the controllers and the hub
    /// are not touched; set them up again from Add).
    func eraseAll() {
        for c in controllers + waiting { remove(c) }
        let d = UserDefaults.standard
        for k in d.dictionaryRepresentation().keys where k.hasPrefix("pending.cid.") { Pending.clear(String(k.dropFirst("pending.cid.".count))) }
        save()
    }
    func remove(_ c: Controller) {
        c.stop()
        if c.record.waiting == true, !c.denied { let client = c.client; Task { await client.leave() } }      // take the request back
        if c.record.waiting == true { Task { await Cloud.clearJoin(cid: c.record.cid) } }
        if let t = c.record.topic { Task { await Cloud.unwatch(topic: t) } }
        Keychain.delete(c.id)
        BatteryAlerts.forget(id: c.id)
        UserDefaults.standard.removeObject(forKey: Prefs.lastSeen(c.id))
        controllers.removeAll { $0.id == c.id }
        SceneStore.shared.prune(controller: c.id)          // scenes that only moved this controller's blinds go with it
        waiting.removeAll { $0.id == c.id }
        save()
    }
}

/// The controllers and the Tilt Hub (by id) that did not get this person's new display name because they did not
/// answer. Each is sent it again when it next answers (ControllerPoll's tellName; HubWatch.refresh for the hub). A
/// refusal counts as answered: an old hub's "no" stays ignored.
@MainActor
enum NameOwed {
    static var ids: Set<String> { Set(UserDefaults.standard.stringArray(forKey: Prefs.nameOwed) ?? []) }
    /// Send the name to `id` with `send`: owed when it did not answer, no longer owed once it answered (yes or no).
    static func tell(_ id: String, _ send: () async throws -> Void) async {
        var owed = false
        do { try await send() } catch let e as TiltError where e.refused {} catch { owed = true }
        var s = ids
        if owed { s.insert(id) } else { s.remove(id) }
        UserDefaults.standard.set(s.sorted(), forKey: Prefs.nameOwed)
    }
}

