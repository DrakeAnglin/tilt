// First setup of a brand-new controller over Bluetooth: find it, become its owner, then put it on the Tilt Hub (it
// hands over the hub's Thread network, sealed with this phone's new key).
// This file is the Bluetooth steps and the screens; the radio itself is SystemRadio (Tilt/BluetoothRadio.swift), and
// the protocol (firmware ble.h) is BluetoothWire in Shared/Bluetooth.swift.
import CoreBluetooth
import CryptoKit
import SwiftUI

/// The Bluetooth radio as BleSetup uses it, by each controller's Bluetooth id: CoreBluetooth in the app
/// (SystemRadio), a fake in the tests. What the radio finds it tells BleSetup (its "radio told" methods).
@MainActor
protocol BleRadio: AnyObject {
    var poweredOn: Bool { get }
    /// Look for controllers in setup mode; `duplicates`: report each one every time it is heard.
    func scan(duplicates: Bool)
    func stopScan()
    func connect(_ id: UUID)
    func cancel(_ id: UUID)
    /// Look for the setup service (`all`: every service).
    func discoverServices(_ id: UUID, all: Bool)
    /// Look for the setup service's two characteristics.
    func discoverCharacteristics(_ id: UUID)
    func write(_ data: Data, to id: UUID)
    func read(_ id: UUID)
}

@MainActor @Observable
final class BleSetup {
    struct Found: Identifiable, Hashable { let id: UUID; let name: String }
    nonisolated static let svc = CBUUID(string: "B11D0001-7A3C-4F52-9E0D-6C2A91D4E5F0")
    nonisolated static let rxId = CBUUID(string: "B11D0002-7A3C-4F52-9E0D-6C2A91D4E5F0")
    nonisolated static let txId = CBUUID(string: "B11D0003-7A3C-4F52-9E0D-6C2A91D4E5F0")

    /// How long each wait lasts (a test makes them short): the look before connecting (`lookTries` of `look`), the
    /// connection, one answer, and the second look for the setup service.
    struct Waits { var look = Duration.milliseconds(200), lookTries = 40, connect = Duration.seconds(15), answer = Duration.seconds(10), rediscover = Duration.seconds(4) }

    var found: [Found] = []
    var problem: String?                              // Bluetooth is off or not allowed
    @ObservationIgnored var waits = Waits()
    @ObservationIgnored private let makeRadio: (@MainActor (BleSetup) -> any BleRadio)?
    private var radio: (any BleRadio)?
    private var peripheral: UUID?
    private var fresh: UUID?
    private var linked = false                        // both characteristics found
    private var stage = "" { didSet { trace.append(String(format: "%.1fs %@", Date().timeIntervalSince(t0), stage)) } }
    @ObservationIgnored private var trace: [String] = []
    @ObservationIgnored private var t0 = Date()
    private var ready: CheckedContinuation<Void, Error>?
    private var writing: CheckedContinuation<Void, Error>?
    private var reading: CheckedContinuation<Data, Error>?

    /// `radio`: made at the first start. A test run has none unless a test gives one: it asks nothing of Bluetooth.
    init(radio: (@MainActor (BleSetup) -> any BleRadio)? = nil) {
        let system: @MainActor (BleSetup) -> any BleRadio = { SystemRadio(setup: $0) }
        makeRadio = radio ?? (Launch.current.testRun ? nil : system)
    }

    func start() {
        if let radio { if radio.poweredOn { radio.scan(duplicates: false) } }
        else if let makeRadio { radio = makeRadio(self) }
    }
    func stop() {
        radio?.stopScan()
        if let peripheral { radio?.cancel(peripheral) }
        peripheral = nil; linked = false
    }

    // ---- the steps
    func connect(_ f: Found) async throws {
        guard let radio, radio.poweredOn else { throw TiltError("Bluetooth is not ready.") }
        if let old = peripheral { radio.cancel(old); peripheral = nil; linked = false }
        // Look again first: a controller that restarted comes back under a new Bluetooth address.
        fresh = nil; trace = []; t0 = Date(); stage = "looking"
        radio.scan(duplicates: true)
        for _ in 0..<waits.lookTries where fresh == nil { try? await Task.sleep(for: waits.look) }
        radio.stopScan()
        guard let p = fresh else { throw TiltError("The controller is not in setup mode anymore. Unplug it, plug it back in, and try again.") }
        peripheral = p; stage = "connecting"
        let wait = waits.connect
        let timeout = Task { do { try await Task.sleep(for: wait) } catch { return }; self.fail(TiltError("Bluetooth got stuck while \(self.stage). [\(self.trace.joined(separator: ", "))]")) }
        defer { timeout.cancel() }
        do { try await withCheckedThrowingContinuation { ready = $0; radio.connect(p) } }
        catch { radio.cancel(p); throw error }
    }
    /// Write one request and read back the answer (raw bytes). The protocol on top is BluetoothWire (Shared/Bluetooth.swift).
    func exchange(_ data: Data) async throws -> Data {
        guard let p = peripheral, linked, let radio else { throw TiltError("Bluetooth is not connected.") }
        let wait = waits.answer
        let timeout = Task { do { try await Task.sleep(for: wait) } catch { return }; self.fail(TiltError("The controller stopped answering over Bluetooth.")) }
        defer { timeout.cancel() }
        try await withCheckedThrowingContinuation { writing = $0; radio.write(data, to: p) }
        return try await withCheckedThrowingContinuation { reading = $0; radio.read(p) }
    }
    var wire: BluetoothWire { BluetoothWire { try await self.exchange($0) } }

    private func fail(_ e: Error) {
        ready?.resume(throwing: e); ready = nil
        writing?.resume(throwing: e); writing = nil
        reading?.resume(throwing: e); reading = nil
    }

    // ---- what the radio told
    func radioChanged(_ state: CBManagerState) {
        switch state {
        case .poweredOn: problem = nil; radio?.scan(duplicates: false)
        case .poweredOff: problem = "Bluetooth is off. Turn it on in Control Center."
        case .unauthorized: problem = "Tilt is not allowed to use Bluetooth. Allow it in Settings > Tilt."
        case .unsupported: problem = "This device has no Bluetooth."
        default: break
        }
    }
    func discovered(_ id: UUID, name: String) {
        fresh = id
        if !found.contains(where: { $0.id == id }) { found.append(Found(id: id, name: name)) }
    }
    func connected(_ id: UUID) { stage = "reading its services"; radio?.discoverServices(id, all: false) }
    func failedToConnect() { fail(TiltError("Could not connect over Bluetooth.")) }
    func disconnected() { linked = false; fail(TiltError("The Bluetooth connection dropped.")) }
    /// The services were read: `setup` says whether the setup service is one of them; `note` is for the trace.
    func foundServices(_ id: UUID, setup: Bool, note: String) {
        stage = note
        guard setup else { fail(TiltError("That is not a Tilt controller.")); return }
        stage = "reading its setup service"
        radio?.discoverCharacteristics(id)
        let wait = waits.rediscover
        Task {
            try? await Task.sleep(for: wait)
            if self.ready != nil, !self.linked { self.stage = "asking again"; self.radio?.discoverServices(id, all: true) }
        }
    }
    /// The controller announced that its services changed: what was found is void, so look again.
    func servicesChanged(_ id: UUID) { stage = "services changed, reading again"; radio?.discoverServices(id, all: false) }
    /// `both`: the setup service has the request and the answer characteristic.
    func foundCharacteristics(both: Bool) {
        linked = both
        if both { ready?.resume(); ready = nil } else { fail(TiltError("That is not a Tilt controller.")) }
    }
    func didWrite(ok: Bool) {
        if ok { writing?.resume() } else { writing?.resume(throwing: TiltError("The controller did not take the request.")) }
        writing = nil
    }
    /// The answer, or nil when it could not be read.
    func didRead(_ value: Data?) {
        if let value { reading?.resume(returning: value) } else { reading?.resume(throwing: TiltError("The controller's answer could not be read.")) }
        reading = nil
    }
}

/// The Tilt Hub as Bluetooth setup needs it: HubWatch in the app, a fake in the tests.
@MainActor
protocol SetupHub: AnyObject {
    var isOwner: Bool { get }
    var record: HubRecord? { get }
    var host: String? { get }
    func client() throws -> HubClient
    func start()
    func refresh() async
    func justAdded()
}
extension HubWatch: SetupHub {}

/// The steps of Bluetooth setup, apart from the screens: connect and pair, look for the Tilt Hub (and the backups it
/// kept), then put the controller on the hub. Only the hub's owner adds controllers.
@MainActor @Observable
final class BluetoothSetupFlow {
    enum Step { case connecting, choose, hubJoining, done }
    /// Puts a paired controller on the hub: the steps for (restore, hub, hub address).
    typealias Onboard = (any ControllerTransport, Hello, Paired) -> (String?, HubClient, String) -> AsyncThrowingStream<OnboardingStep, Error>
    var step = Step.connecting
    var hello: Hello?
    var problem: String?
    var hubStatus = ""
    var backups: [HubBackup] = []
    /// The hub could not be asked for its backups (not the same as "it kept none"): said on the choice screen.
    var backupsProblem: String?
    var restoreFrom = ""                                     // "" = start fresh
    private var paired: Paired?
    @ObservationIgnored private var transport: (any ControllerTransport)?   // sealed commands over Bluetooth, once paired
    // Kept across tries: a second one after it left Bluetooth only waits.
    @ObservationIgnored private var onboarding: ((String?, HubClient, String) -> AsyncThrowingStream<OnboardingStep, Error>)?
    @ObservationIgnored private let connect: () async throws -> BluetoothWire
    @ObservationIgnored private let hub: any SetupHub
    @ObservationIgnored private let mine: () -> Set<String>
    @ObservationIgnored private let onboard: Onboard
    @ObservationIgnored private let phoneName: @MainActor () -> String

    /// `connect`: reach the controller and return the wire to it. `mine`: the controllers this phone has.
    init(connect: @escaping () async throws -> BluetoothWire, hub: any SetupHub, mine: @escaping () -> Set<String>,
         onboard: @escaping Onboard, phoneName: @escaping @MainActor () -> String = { AppModel.myName }) {
        self.connect = connect; self.hub = hub; self.mine = mine; self.onboard = onboard; self.phoneName = phoneName
    }
    /// The app's: the controller `device` through `ble`, kept in `model`.
    convenience init(ble: BleSetup, device: BleSetup.Found, hub: any SetupHub, model: AppModel) {
        self.init(connect: { try await ble.connect(device); return ble.wire }, hub: hub, mine: { Set(model.controllers.map(\.id)) },
                  onboard: { transport, h, p in
                      let o = ControllerOnboarding(transport: transport, store: AppControllers(model: model), hello: h, paired: p,
                                                   leftBluetooth: { await ble.stop() })
                      return { o.run(restore: $0, hub: $1, hubHost: $2) }
                  })
    }

    func begin() async {
        problem = nil
        do {
            let wire = try await connect()
            let h = try await wire.hello()
            let p: Paired
            if h.owned == 1 {
                guard let mine = Pending.load(h.id) else { throw TiltError("This controller already has an owner. Ask them to share it with you.") }
                p = mine                                               // this phone started setting it up earlier
            } else {
                p = try await wire.pair(phoneName: phoneName())
                Pending.save(h.id, p)
            }
            guard let boot = Data(hex: h.boot), boot.count == 4 else { throw TiltError("The controller gave a bad answer.") }
            hello = h; paired = p; transport = wire.client(p, boot: boot).transport; onboarding = nil
            await lookForHub()
            step = .choose
        } catch { problem = error.localizedDescription }
    }
    func lookForHub() async {
        backupsProblem = nil
        hub.start()
        await hub.refresh()
        guard hub.isOwner, let h = hello else { return }
        let mine = mine()
        // This controller's own backup (it was reset), or one of a controller that is gone (it is replaced).
        do { backups = try await hub.client().backups().filter { $0.id == h.id || !mine.contains($0.id) } } catch {
            backups = []
            backupsProblem = "Tilt could not ask your Tilt Hub for saved settings, so a restore is not offered."
        }
        if backups.contains(where: { $0.id == h.id }) { restoreFrom = h.id }
    }
    /// Onto the Tilt Hub: the steps are ControllerOnboarding's (Shared/ControllerOnboarding.swift).
    func joinHub() async {
        guard let h = hello, let p = paired, hub.isOwner, let hubHost = hub.host, let hubClient = try? hub.client() else {
            problem = hub.isOwner ? "The Tilt Hub is not on your Wi-Fi right now. Check it is plugged in, then try again." : "Only the Tilt Hub's owner can add controllers to it."
            return
        }
        problem = nil; step = .hubJoining
        do {
            if onboarding == nil {
                guard let transport else { throw TiltError("The Bluetooth link to the controller was lost. Start the setup again.") }
                onboarding = onboard(transport, h, p)
            }
            for try await s in onboarding!(restoreFrom.isEmpty ? nil : restoreFrom, hubClient, hubHost) {
                if let w = Self.words(s) { hubStatus = w } else { hub.justAdded(); step = .done }
            }
        } catch { problem = error.localizedDescription; step = .choose }
    }
    /// The line while it joins; nil once it is done.
    static func words(_ s: OnboardingStep) -> String? {
        switch s {
        case .gettingNetwork: "Getting the hub's network…"
        case .restoring: "Restoring its settings…"
        case .joining: "Joining the hub…"
        case .waitingOnHub: "Waiting for it on the hub…"
        case .lettingHubIn: "Letting the hub in…"
        case .done: nil
        }
    }
}

/// The screens: connect, the Tilt Hub (and an optional restore), joining, done.
struct BluetoothSetupView: View {
    @Environment(HubWatch.self) private var hub
    let finished: () -> Void
    @State private var flow: BluetoothSetupFlow

    init(ble: BleSetup, device: BleSetup.Found, hub: HubWatch, model: AppModel, finished: @escaping () -> Void) {
        _flow = State(initialValue: BluetoothSetupFlow(ble: ble, device: device, hub: hub, model: model))
        self.finished = finished
    }
    init(flow: BluetoothSetupFlow, finished: @escaping () -> Void) { _flow = State(initialValue: flow); self.finished = finished }

    var body: some View {
        @Bindable var flow = flow
        Form {
            Group {
            switch flow.step {
            case .connecting:
                Section { if flow.problem == nil { HStack(spacing: 12) { SlatLoader(size: 22); Text("Connecting over Bluetooth…") } } }
            case .choose:
                if !hub.isOwner {
                    Section {
                        Label(hub.record == nil ? "Connect to your Tilt Hub first" : "Only the hub's owner can add controllers", systemImage: "point.3.connected.trianglepath.dotted").font(.headline)
                        Text(hub.record == nil ? "Blinds controllers connect through a Tilt Hub. On the Blinds page, connect to your hub (it shows up there when it is plugged in and this iPhone is on the same Wi-Fi), then come back here." : "Ask the hub's owner to add this controller, or to make you an owner of the hub.").font(.subheadline).foregroundStyle(.secondary)
                        Button("Check Again", systemImage: "arrow.clockwise") { Task { await flow.lookForHub() } }
                    }
                } else {
                    if let why = flow.backupsProblem { BackupsProblem(why: why) { Task { await flow.lookForHub() } } }
                    if !flow.backups.isEmpty {
                        Section {
                            Picker("Settings", selection: $flow.restoreFrom) {
                                Text("Start fresh").tag("")
                                ForEach(flow.backups) { b in Text("Restore \(b.name)").tag(b.id) }
                            }
                        } header: { Text("Replacing a controller?") } footer: {
                            Text("Your Tilt Hub kept the settings of these controllers: blind names, blind setup, schedules. A restored controller also takes over the old one's place in Apple Home.")
                        }
                    }
                    Section {
                        Button { Task { await flow.joinHub() } } label: { Label("Connect to the Tilt Hub", systemImage: "point.3.connected.trianglepath.dotted").font(.body.weight(.semibold)) }
                    } footer: { Text("It joins the hub over Thread and shows up in Apple Home through the hub, with no extra setup.") }
                }
            case .hubJoining:
                Section {
                    HStack(spacing: 12) { SlatLoader(size: 22); Text(flow.hubStatus) }
                } footer: { ProgressWords(steps: ["This can take a minute.", "Still working: the controller checks in with the hub about once a second.", "Hang on, nearly there…"]) }
            case .done:
                Section {
                    Label("\(flow.hello?.name ?? "Your controller") is ready", systemImage: "checkmark.circle.fill").foregroundStyle(Palette.good).font(.headline)
                    Text(hub.inHome ? "It is on your Tilt Hub. It shows up in Apple Home by itself in a moment." : "It is on your Tilt Hub. Add the hub to Apple Home once (in the controller's settings) and all its blinds show up.").font(.subheadline).foregroundStyle(.secondary)
                    if flow.restoreFrom.isEmpty { Text("Next, open its room and use the gear to run setup for each blind.").font(.subheadline).foregroundStyle(.secondary) }
                }
                Section { Button("Done") { finished() } }
            }
            if let problem = flow.problem {
                Section {
                    Label(problem, systemImage: "exclamationmark.triangle").foregroundStyle(Palette.warning)
                    if flow.step == .connecting { Button("Try Again") { Task { await flow.begin() } } }
                }
            }
        }
        }
        .navigationTitle("New Controller").navigationBarTitleDisplayMode(.inline)
        .task { await flow.begin() }
    }
}

/// The hub's backups could not be read: said, with a way to ask again. Starting fresh stays the Owner's call.
struct BackupsProblem: View {
    let why: String
    let checkAgain: () -> Void
    var body: some View {
        Section {
            Label(why, systemImage: "exclamationmark.triangle").foregroundStyle(Palette.warning)
            Button("Check Again", systemImage: "arrow.clockwise", action: checkAgain)
        }
    }
}

/// The app's model as the place an onboarded controller is kept.
struct AppControllers: ControllerStore {
    let model: AppModel
    @MainActor func adopt(_ h: Hello, host: String, paired p: Paired) async -> ControllerClient {
        model.adopt(h, host: host, paired: p)
        Pending.clear(h.id)
        return model.controllers.first { $0.id == h.id }?.client ?? ControllerClient(transport: Link(host: host, cid: p.cid, key: p.key))
    }
}

/// A pairing made over Bluetooth whose setup is not finished yet (the controller is not on the hub).
enum Pending {
    static func save(_ id: String, _ p: Paired) {
        Keychain.save("pending-" + id, p.key.withUnsafeBytes { Data($0) })
        UserDefaults.standard.set(p.cid.hex, forKey: "pending.cid." + id)
    }
    static func load(_ id: String) -> Paired? {
        guard let k = Keychain.load("pending-" + id), let cid = UserDefaults.standard.string(forKey: "pending.cid." + id).flatMap(Data.init(hex:)) else { return nil }
        return Paired(cid: cid, key: SymmetricKey(data: k), owner: true)
    }
    static func clear(_ id: String) { Keychain.delete("pending-" + id); UserDefaults.standard.removeObject(forKey: "pending.cid." + id) }
}

/// A line under a long wait that changes every few seconds, so it is clear the app is still working.
struct ProgressWords: View {
    let steps: [String]
    @State private var i = 0
    var body: some View {
        Text(steps[min(i, steps.count - 1)])
            .foregroundStyle(.secondary)
            .contentTransition(.opacity)
            .animation(.easeInOut, value: i)
            .task { while !Task.isCancelled { try? await Task.sleep(for: .seconds(4)); if i < steps.count - 1 { i += 1 } } }
    }
}
