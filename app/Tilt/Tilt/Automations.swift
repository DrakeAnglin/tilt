// Schedules (run by the controllers, so they work with the phone away) and Scenes (kept on the controllers, run
// with one tap from any phone in the home).
import CoreLocation
import SwiftUI

// Schedule and BlindTarget live in Shared/SchedulePlan.swift.

// BlindScene and ScenePlan (kept on the controllers) live in Shared/ScenePlan.swift; running, keeping a copy on the
// phone and pruning in Shared/Scenes.swift.

/// The Scenes, kept on the controllers and shared by every phone with a key. The phone keeps a copy (for Siri,
/// Shortcuts, and controllers it cannot reach right now). One store for every page that shows them.
@MainActor @Observable
final class SceneStore {
    static let shared = SceneStore()
    var scenes: [BlindScene] = Scenes.load()
    private var read: [String: [SceneSlot]] = [:]       // per controller, as last read
    private var localOnly: Set<String> = []             // controllers whose firmware does not keep Scenes: their part stays on this phone
    private var lastLoad = Date.distantPast
    private var edits = 0                               // saves so far: a read that started before one is out of date

    /// Keep the copy on this phone.
    func save() { Scenes.save(scenes) }
    func run(_ scene: BlindScene, controllers: [Controller]) {
        let clients = Dictionary(controllers.map { ($0.id, $0.client) }, uniquingKeysWith: { a, _ in a })
        Task {
            let r = await Scenes.run(scene, clients: clients)
            for (id, why) in r.failed { controllers.first { $0.id == id }?.lastError = why }
        }
    }
    /// A controller was removed: the scenes that only moved its blinds go with it.
    func prune(controller id: String) {
        let left = Scenes.prune(scenes, controller: id)
        if left.count != scenes.count { scenes = left; save() }
    }

    /// Read the Scenes from the controllers. `soon`: skip it if they were read a moment ago.
    func load(_ controllers: [Controller], soon: Bool = false) async {
        if soon, Date().timeIntervalSince(lastLoad) < 15 { return }
        let got = await refresh(controllers)
        // Scenes never on a controller yet (made before the controllers kept them, or while one could not): put them
        // there now, once every controller they cover answers, so the other phones see them.
        for s in scenes where !s.seen && !s.tilts.isEmpty && s.tilts.keys.allSatisfy({ got[$0.controller] != nil }) {
            try? await save(s, controllers: controllers)
        }
    }
    /// Read every controller's Scenes and put them together with this phone's copy. Returns what each one answered.
    private func refresh(_ controllers: [Controller]) async -> [String: [SceneSlot]] {
        lastLoad = Date()
        let startEdits = edits
        var got: [String: [SceneSlot]] = [:], old: Set<String> = []
        await withTaskGroup(of: (String, [SceneSlot]?, Bool).self) { g in
            for c in controllers {
                let client = c.client, id = c.id
                g.addTask {
                    do { let l = try await client.scenes(); return (id, l, l == nil) } catch { return (id, nil, false) }
                }
            }
            for await (id, l, isOld) in g { if let l { got[id] = l } else if isOld { old.insert(id) } }
        }
        if edits != startEdits { return got }            // a save landed meanwhile: this read is older than it, keep what the save left
        read = got; localOnly = old
        let known = Set(controllers.map(\.id))           // a controller taken off this phone takes its blinds out of the Scenes here
        scenes = ScenePlan.scenes(read: got, kept: scenes.map { var s = $0; s.tilts = s.tilts.filter { known.contains($0.key.controller) }; return s })
        save()
        return got
    }

    /// Save (or delete) a Scene on every controller it covers, and keep the copy here.
    func save(_ scene: BlindScene, delete: Bool = false, controllers: [Controller]) async throws {
        var s = scene
        s.name = ScenePlan.fitName(s.name)                  // what the controller keeps, so every phone reads back the same
        if s.name.isEmpty { s.name = "Scene" }
        s.tilts = s.tilts.filter { t in controllers.contains { $0.id == t.key.controller } }
        if s.gid == 0 { s.gid = UInt32.random(in: 1...UInt32.max) }
        s.ver = UInt32(Date().timeIntervalSince1970)
        let name = { (id: String) in controllers.first { $0.id == id }?.state?.name ?? "A controller" }
        let ports = Dictionary(uniqueKeysWithValues: controllers.compactMap { c in c.state.map { (c.id, $0.b.count) } })
        // A controller that did not answer last time, or had firmware without Scenes, may have since: ask again first.
        if s.tilts.keys.contains(where: { read[$0.controller] == nil }) { _ = await refresh(controllers) }
        let writes: [SceneWrite]
        do { writes = try ScenePlan.writes(s, delete: delete, read: read, localOnly: localOnly, ports: ports) }
        catch { throw ScenePlan.problem(error, name: name) }
        edits += 1
        do {
            for w in writes {
                try await controllers.first { $0.id == w.controller }?.client.setScene(w.value)
                // A refresh during the write may have left this controller out of `read`: it stays "not read" until the next one.
                if let i = read[w.controller]?.firstIndex(where: { $0.gid == s.gid }) { read[w.controller]?.remove(at: i) }
                if w.value.mask != 0 { read[w.controller]?.append(w.value) }
            }
        } catch {
            _ = await refresh(controllers)                  // some were written: show what the controllers have now (only read: no retry loop)
            throw error
        }
        s.seen = !s.tilts.keys.contains { localOnly.contains($0.controller) }     // all of it is on the controllers
        if delete { scenes.removeAll { $0.id == s.id } }
        else if let i = scenes.firstIndex(where: { $0.id == s.id }) { scenes[i] = s } else { scenes.append(s) }
        save()
    }
}

/// The scenes as a row of tiles: tap to run, hold to edit or delete, and a tile to make a new one.
struct ScenesRow: View {
    @Environment(AppModel.self) private var model
    @Environment(\.scenePhase) private var phase
    @State private var editing: BlindScene?
    @State private var ran: UUID?
    @State private var problem: String?
    var body: some View {
        let store = SceneStore.shared
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 10) {
                ForEach(store.scenes) { sc in
                    // A Menu per tile, not .contextMenu: inside a List row (the Automations tab) every tile's context menu
                    // opened the row's first tile, so Edit or Delete acted on the wrong Scene.
                    Menu {
                        Button("Edit", systemImage: "pencil") { editing = sc }
                        Button("Delete", systemImage: "trash", role: .destructive) { change(sc, delete: true) }
                    } label: {
                        VStack(spacing: 8) { Image(systemName: sc.symbol).font(.title2); Text(sc.name).font(.footnote.weight(.semibold)).lineLimit(1) }
                            .frame(width: 104, height: 84)
                            .card(radius: 20)
                    } primaryAction: { ran = sc.id; store.run(sc, controllers: model.controllers) }
                    .buttonStyle(.plain)
                    .accessibilityHint("Runs the scene. Hold to edit or delete.")
                }
                Button { editing = BlindScene() } label: {
                    VStack(spacing: 8) { Image(systemName: "plus").font(.title2); Text("New Scene").font(.footnote.weight(.semibold)) }
                        .frame(width: 104, height: 84).foregroundStyle(.tint)
                        .background(RoundedRectangle(cornerRadius: 16, style: .continuous).strokeBorder(.tint.opacity(0.4), style: StrokeStyle(lineWidth: 1.5, dash: [5])))
                }
                .buttonStyle(.plain)
                .disabled(model.controllers.isEmpty)
            }
            .padding(.vertical, 2)
        }
        .sensoryFeedback(.impact, trigger: ran)
        .task(id: model.controllers.map(\.id)) { await store.load(model.controllers, soon: true) }
        .onChange(of: phase) { if phase == .active { Task { await store.load(model.controllers, soon: true) } } }   // another phone may have changed them
        .sheet(item: $editing) { sc in
            SceneEditor(scene: sc) { new in change(new) }
        }
        .alert("Scene not saved", isPresented: Binding(get: { problem != nil }, set: { if !$0 { problem = nil } })) {
            Button("OK", role: .cancel) {}
        } message: { Text(problem ?? "") }
    }
    private func change(_ sc: BlindScene, delete: Bool = false) {
        Task {
            do { try await SceneStore.shared.save(sc, delete: delete, controllers: model.controllers) }
            catch { problem = error.localizedDescription }
        }
    }
}

// AutomationStore, ScheduleNote and ScheduleForm live in Shared/ScheduleStore.swift.
extension Controller: ScheduleHolder { var scheduleName: String { state?.name ?? record.name } }

struct AutomationsTab: View {
    @Environment(AppModel.self) private var model
    @State private var store = AutomationStore()
    @State private var editing: Schedule?
    @State private var problem: String?
    @State private var locator = Locator()
    @State private var ran: UInt32?
    /// What the page works out (who may change what, the lines under a Schedule): AutomationsPage, below.
    private var page: AutomationsPage { AutomationsPage(controllers: model.controllers) }
    private var owner: Bool { page.owner }

    var body: some View {
        NavigationStack {
            List {
            Group {
                Section("Scenes") {
                    ScenesRow().listRowInsets(EdgeInsets(top: 6, leading: 2, bottom: 6, trailing: 0)).listRowBackground(Color.clear)
                }
                Section {
                    ForEach(store.schedules) { s in
                        HStack(spacing: 12) {
                            Button { ran = s.id; page.runNow(s) } label: { Image(systemName: "play.fill").frame(width: 34, height: 34).background(.tint.opacity(0.15), in: Circle()) }
                                .buttonStyle(.borderless).accessibilityLabel("Run now")
                                .sensoryFeedback(.impact, trigger: ran)
                            Button { if owner { editing = s } } label: {
                                VStack(alignment: .leading, spacing: 3) {
                                    HStack(spacing: 6) {
                                        Text(s.whenText).font(.headline)
                                        if s.ramp > 0 { Image(systemName: s.kind == 2 || s.kind == 4 ? "sunset" : "sunrise").font(.footnote).foregroundStyle(Palette.warning) }
                                    }
                                    Text("\(s.actionText) · \(s.daysText) · \(page.blindNames(s))").font(.footnote).foregroundStyle(.secondary).lineLimit(2)
                                    ForEach(page.lastRunLines(s), id: \.self) { Text($0).font(.caption).foregroundStyle(.secondary) }
                                    ForEach(store.notes(s), id: \.self) { n in Text(n.text).font(.caption).foregroundStyle(n.warn ? Palette.warning : Color.secondary) }
                                }
                                .frame(maxWidth: .infinity, alignment: .leading).contentShape(Rectangle())      // the whole row opens it, not just the words
                            }
                            .buttonStyle(.plain)
                            Toggle("On", isOn: Binding(get: { s.on }, set: { on in var c = s; c.on = on; save(c) })).labelsHidden().disabled(!owner)
                        }
                    }
                    if owner { Button("New Schedule", systemImage: "plus") { editing = Schedule(targets: store.everyBlind(model.controllers)) } }
                } header: { Text("Schedules") } footer: {
                    VStack(alignment: .leading, spacing: 8) {
                        Text(TiltWords.homeAutomations)
                        if let sun = store.sun { Text("Today: sunrise \(sun.rise.formatted(date: .omitted, time: .shortened)), sunset \(sun.set.formatted(date: .omitted, time: .shortened)).") }
                        if !owner { Text("Only an owner can add or change schedules.") }
                        if owner { Button(store.placeButton) { setPlace() }.font(.footnote) }
                    }
                }
                if let problem { Section { Label(problem, systemImage: "exclamationmark.triangle").foregroundStyle(Palette.warning) } }
            }
            .listRowBackground(RowGlass())      // rows are glass over the sky, not solid white
        }
            .skyPage()
            .navigationTitle("Automations")
            .task { await store.load(model.controllers) }
            .refreshable { await model.refresh(); await store.load(model.controllers) }
            .sheet(item: $editing) { item in ScheduleEditor(schedule: item, isNew: !store.schedules.contains { $0.id == item.id }, everyBlind: store.everyBlind(model.controllers), panels: store.panels) { s, del in save(s, delete: del) } }
        }
    }

    private func save(_ s: Schedule, delete: Bool = false) {
        Task { do { try await store.save(s, delete: delete, controllers: model.controllers); problem = nil } catch { problem = error.localizedDescription } }
    }
    private func setPlace() {
        Task { problem = nil; problem = await page.setPlace(locator: locator, store: store) }
    }
}

/// The Automations page's rules, apart from its layout. Schedules are the owners' to change; anyone can run one.
@MainActor
struct AutomationsPage {
    let controllers: [Controller]
    /// May add and change Schedules: an Owner of at least one controller.
    var owner: Bool { controllers.contains { $0.record.owner } }

    /// Every blind that is set up, on every controller.
    func allTargets() -> Set<BlindTarget> {
        var t = Set<BlindTarget>()
        for c in controllers { for (i, b) in (c.state?.b ?? []).enumerated() where b.ready { t.insert(BlindTarget(controller: c.id, blind: i)) } }
        return t
    }
    func blindNames(_ s: Schedule) -> String {
        let all = allTargets()
        if !all.isEmpty && s.targets.isSuperset(of: all) { return "All blinds" }
        let names = s.targets.sorted { ($0.controller, $0.blind) < ($1.controller, $1.blind) }.compactMap { t in controllers.first { $0.id == t.controller }?.state?.b[safe: t.blind]?.name }
        return names.isEmpty ? "No blinds" : names.joined(separator: ", ")
    }
    /// When a light Schedule last ran: one line, or one per controller (named) when it covers more than one.
    func lastRunLines(_ s: Schedule) -> [String] {
        guard s.isLight else { return [] }
        let many = Set(s.targets.map(\.controller)).count > 1
        return s.lastRun.keys.sorted().compactMap { c in
            let r = s.lastRun[c]!
            let time = Calendar.current.isDateInToday(r.at) ? r.at.formatted(date: .omitted, time: .shortened)
                                                            : r.at.formatted(.dateTime.weekday(.abbreviated).hour().minute())
            guard let line = TiltWords.lastRun(why: r.why, kind: s.kind, time: time) else { return nil }
            let name = controllers.first { $0.id == c }?.state?.name ?? "A controller"
            return many ? "\(name): \(line)" : line
        }
    }
    /// Do what the schedule does, right now.
    func runNow(_ s: Schedule) {
        for t in s.targets {
            guard let c = controllers.first(where: { $0.id == t.controller }), c.state?.b[safe: t.blind]?.ready == true else { continue }
            c.go(blind: t.blind, tilt: s.tilt)
        }
    }
    /// Send this phone's location to every controller, then read the Schedules again. Returns the problem, if any.
    func setPlace(locator: Locator, store: AutomationStore) async -> String? {
        guard let place = await locator.once() else { return "Tilt could not get this phone's location. Allow location for Tilt in Settings." }
        for c in controllers { try? await c.client.setLocation(latitude: place.latitude, longitude: place.longitude) }
        await store.load(controllers)
        return nil
    }
}

struct ScheduleEditor: View {
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss
    @State var schedule: Schedule
    let isNew: Bool
    /// Every Port of every controller: what "All blinds" saves.
    let everyBlind: Set<BlindTarget>
    /// Per controller: what it reported as "panel" (AutomationStore.panels), for the Light trigger.
    let panels: [String: Int]
    let done: (Schedule, Bool) -> Void
    @State private var custom = false
    @State private var all = true
    /// What can be picked and saved (Shared/ScheduleStore.swift).
    private var form: ScheduleForm { ScheduleForm(schedule: schedule, isNew: isNew, all: all, everyBlind: everyBlind, panels: panels) }

    var body: some View {
        NavigationStack {
            Form {
            Group {
                Section {
                    Picker("Starts", selection: $schedule.kind) {
                        ForEach(form.kinds, id: \.self) { Text(TiltWords.kindName($0)).tag($0) }
                    }
                    if schedule.kind == 0 {
                        DatePicker("Time", selection: Binding(get: { Calendar.current.date(bySettingHour: schedule.minute / 60, minute: schedule.minute % 60, second: 0, of: .now) ?? .now },
                                                              set: { let c = Calendar.current.dateComponents([.hour, .minute], from: $0); schedule.minute = (c.hour ?? 0) * 60 + (c.minute ?? 0) }), displayedComponents: .hourAndMinute)
                    } else {
                        Stepper(ScheduleEditing.offsetText(schedule.offset), value: $schedule.offset, in: -120...120, step: 5)
                    }
                    HStack(spacing: 6) {
                        ForEach(0..<7, id: \.self) { d in
                            let on = schedule.days >> d & 1 == 1
                            Text(["S", "M", "T", "W", "T", "F", "S"][d]).font(.subheadline.weight(.semibold))
                                .frame(maxWidth: .infinity, minHeight: 36)
                                .background(on ? Palette.accent : Palette.fill, in: Circle())
                                .foregroundStyle(on ? Palette.onAccent : Color.primary)
                                .onTapGesture { schedule.days ^= 1 << d }
                                .accessibilityAddTraits(on ? [.isButton, .isSelected] : .isButton)
                        }
                    }
                } header: { Text("When") } footer: { if let f = form.footer { Text(f) } }
                Section("Do this") {
                    Picker("Tilt", selection: Binding(get: { custom ? 1 : schedule.tilt }, set: { custom = ScheduleEditing.pick($0, into: &schedule) })) {
                        Text("Open").tag(0); Text("Close up").tag(100); Text("Close down").tag(-100); Text("Other").tag(1)
                    }
                    if custom {
                        HStack(spacing: 14) {
                            SlatView(tilt: Double(schedule.tilt)).frame(width: 56, height: 70)
                            VStack(alignment: .leading) {
                                Text(TiltWords.long(Double(schedule.tilt)))
                                Slider(value: Binding(get: { Double(schedule.tilt) }, set: { schedule.tilt = Int($0) }), in: -100...100, step: 5)
                            }
                        }
                    }
                    Picker("Gently, over", selection: $schedule.ramp) { Text("Off").tag(0); Text("5 min").tag(5); Text("10 min").tag(10); Text("20 min").tag(20); Text("30 min").tag(30) }
                }
                Section {
                    Toggle("All Blinds", isOn: $all)
                } header: { Text("Blinds") } footer: { Text(all ? "Every blind moves together, including any you add later." : "Pick the blinds this schedule moves.") }
                if !all {
                ForEach(model.controllers) { c in
                    Section(c.state?.name ?? c.record.name) {
                        ForEach(Array((c.state?.b ?? []).enumerated()), id: \.offset) { i, b in
                            if b.hid == 0 {
                                let t = BlindTarget(controller: c.id, blind: i)
                                Button { ScheduleEditing.flip(t, in: &schedule) } label: {
                                    HStack { Text(b.name).foregroundStyle(.primary); Spacer(); if schedule.targets.contains(t) { Image(systemName: "checkmark").fontWeight(.semibold) } }
                                }
                            }
                        }
                    }
                }
                }
                if !isNew { Section { Button("Delete Schedule", role: .destructive) { done(schedule, true); dismiss() } } }
            }
        }
            .navigationTitle(isNew ? "New Schedule" : "Schedule").navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) { Button("Save") { done(ScheduleEditing.saved(schedule, all: all, everyBlind: everyBlind), false); dismiss() }.disabled(!form.canSave) }
            }
            .onAppear {
                custom = ScheduleEditing.isCustom(schedule.tilt)
                all = ScheduleEditing.startsAll(schedule, isNew: isNew, controllers: model.controllers)
            }
        }
    }
}

/// What the Schedule and Scene editors work out before they save.
@MainActor
enum ScheduleEditing {
    /// A tilt that is none of Open, Close up and Close down: the editor shows the slider.
    static func isCustom(_ tilt: Int) -> Bool { ![0, 100, -100].contains(tilt) }
    /// The Tilt picker: Open, Close up, Close down, or Other (1), which starts at 50. Returns whether it is Other.
    static func pick(_ tag: Int, into s: inout Schedule) -> Bool {
        if tag == 1 { s.tilt = 50; return true }
        s.tilt = tag
        return false
    }
    static func offsetText(_ offset: Int) -> String { offset == 0 ? "Exactly then" : "\(abs(offset)) min \(offset > 0 ? "after" : "before")" }
    /// Tap a blind: in the Schedule, or out of it.
    static func flip(_ t: BlindTarget, in s: inout Schedule) { if s.targets.contains(t) { s.targets.remove(t) } else { s.targets.insert(t) } }
    /// What Save keeps: "All Blinds" saves every Port of every controller, so blinds added later move too.
    static func saved(_ s: Schedule, all: Bool, everyBlind: Set<BlindTarget>) -> Schedule {
        var s = s
        if all { s.targets = everyBlind }
        return s
    }
    /// "All Blinds" starts on for a new Schedule, and for one that already covers every blind that is shown.
    static func startsAll(_ s: Schedule, isNew: Bool, controllers: [Controller]) -> Bool {
        let shown = Set(controllers.flatMap { c in (c.state?.b ?? []).enumerated().filter { $0.element.listed }.map { BlindTarget(controller: c.id, blind: $0.offset) } })
        return isNew || s.targets.isSuperset(of: shown)
    }
    /// A Scene saves once it moves a blind and has a name the controller can keep.
    static func canSave(_ scene: BlindScene) -> Bool { !scene.tilts.isEmpty && !ScenePlan.fitName(scene.name).isEmpty }
}

struct SceneEditor: View {
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss
    @State var scene: BlindScene
    let done: (BlindScene) -> Void
    private let symbols = ["sun.max", "moon", "sunrise", "sunset", "film", "bed.double", "eye.slash", "book", "tv", "sparkles"]

    var body: some View {
        NavigationStack {
            Form {
            Group {
                Section("Name") {
                    TextField("Name", text: $scene.name)
                        .onChange(of: scene.name) { if ScenePlan.limitName(scene.name) != scene.name { scene.name = ScenePlan.limitName(scene.name) } }
                }
                Section("Icon") {
                    ScrollView(.horizontal, showsIndicators: false) {
                        HStack(spacing: 10) {
                            ForEach(symbols, id: \.self) { s in
                                Image(systemName: s).font(.title3).frame(width: 46, height: 46)
                                    .background(scene.symbol == s ? Palette.fillSelected : Palette.fill, in: Circle())
                                    .onTapGesture { scene.symbol = s }
                            }
                        }
                    }
                }
                ForEach(model.controllers) { c in
                    Section(c.state?.name ?? c.record.name) {
                        ForEach(Array((c.state?.b ?? []).enumerated()), id: \.offset) { i, b in
                            if b.hid == 0 {
                                let t = BlindTarget(controller: c.id, blind: i)
                                VStack(alignment: .leading, spacing: 8) {
                                    Toggle(b.name, isOn: Binding(get: { scene.tilts[t] != nil }, set: { scene.tilts[t] = $0 ? Int(b.tilt ?? 0) : nil }))
                                    if let v = scene.tilts[t] {
                                        HStack(spacing: 12) {
                                            SlatView(tilt: Double(v)).frame(width: 44, height: 56)
                                            VStack(alignment: .leading) {
                                                Text(TiltWords.long(Double(v))).font(.footnote).foregroundStyle(.secondary)
                                                Slider(value: Binding(get: { Double(v) }, set: { scene.tilts[t] = Int($0) }), in: -100...100, step: 5)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
            .navigationTitle("Scene").navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) { Button("Save") { done(scene); dismiss() }.disabled(!ScheduleEditing.canSave(scene)) }
            }
        }
    }
}

/// Where the phone's location comes from: the system (SystemLocation) in the app, a fake in the tests.
@MainActor
protocol LocationSource: AnyObject {
    var status: CLAuthorizationStatus { get }
    /// Show the pop-up that asks to use the location.
    func askPermission()
    /// Ask for one fix.
    func askFix()
    /// Told when the answer to the pop-up comes, and when a fix comes (nil: none).
    var changed: (() -> Void)? { get set }
    var located: ((CLLocationCoordinate2D?) -> Void)? { get set }
}

/// This phone's location, once, for sunrise and sunset. Only sent to the user's own controllers.
@MainActor
final class Locator {
    private let source: any LocationSource
    private var waiting: CheckedContinuation<CLLocationCoordinate2D?, Never>?
    private var asking: CheckedContinuation<Void, Never>?
    init(source: (any LocationSource)? = nil) {
        let source = source ?? SystemLocation()
        self.source = source
        source.changed = { [weak self] in
            guard let self, self.source.status != .notDetermined else { return }
            self.asking?.resume(); self.asking = nil
        }
        source.located = { [weak self] at in self?.waiting?.resume(returning: at); self?.waiting = nil }
    }
    func once() async -> CLLocationCoordinate2D? {
        if waiting != nil { return nil }
        if source.status == .notDetermined {              // wait for the answer to the pop-up before asking for a fix
            await withCheckedContinuation { c in asking = c; source.askPermission() }
        }
        guard source.status == .authorizedWhenInUse || source.status == .authorizedAlways else { return nil }
        return await withCheckedContinuation { c in waiting = c; source.askFix() }
    }
}

/// The system's location, through CLLocationManager.
@MainActor
final class SystemLocation: NSObject, LocationSource, CLLocationManagerDelegate {
    private let manager = CLLocationManager()
    var changed: (() -> Void)?
    var located: ((CLLocationCoordinate2D?) -> Void)?
    override init() { super.init(); manager.delegate = self; manager.desiredAccuracy = kCLLocationAccuracyKilometer }
    var status: CLAuthorizationStatus { manager.authorizationStatus }
    func askPermission() { manager.requestWhenInUseAuthorization() }
    func askFix() { manager.requestLocation() }
    nonisolated func locationManagerDidChangeAuthorization(_ m: CLLocationManager) { Task { @MainActor in changed?() } }
    nonisolated func locationManager(_ m: CLLocationManager, didUpdateLocations l: [CLLocation]) {
        let at = l.last?.coordinate
        Task { @MainActor in located?(at) }
    }
    nonisolated func locationManager(_ m: CLLocationManager, didFailWithError e: Error) { Task { @MainActor in located?(nil) } }
}
