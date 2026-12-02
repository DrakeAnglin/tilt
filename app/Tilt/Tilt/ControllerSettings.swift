// One controller's settings: general options, Apple Home, people, its blinds, firmware.
import CoreImage.CIFilterBuiltins
import SwiftUI

struct ControllerSettingsView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss
    let controller: Controller
    @State private var page: ControllerSettingsModel
    @State private var removing: PhoneKey?
    @State private var review: JoinAsk?
    @State private var renaming: PhoneKey?
    @State private var newName = ""
    @State private var home: HomeSetup.Code?
    @State private var homeTask: Task<Void, Never>?
    @State private var confirmRemove = false
    @AppStorage(Prefs.devMode) private var devMode = false

    init(controller: Controller) { self.controller = controller; _page = State(initialValue: ControllerSettingsModel(controller: controller)) }

    var body: some View {
        @Bindable var page = page
        let cfg = page.cfg, problem = page.problem, phones = page.phones
        List {
            Group {
            if !page.owner { Section { Label("You can open and close these blinds. Only an owner can change settings.", systemImage: "lock") } }
            if controller.needsUpdate { Section { FirmwareNotice(controller: controller) } }
            if let cfg {
              if page.owner {       // settings, setup and Apple Home are the owners'
                Section {
                    TextField("Name", text: $page.name).submitLabel(.done)
                        .onChange(of: page.name) { page.limitName() }   // stops at what the controller keeps
                        .onSubmit { page.submitName() }
                    Picker("\u{201C}Close\u{201D} tilts the slats", selection: Binding(get: { cfg.closeUp }, set: { v in change { try await $0.setCloseUp(v == 1) } })) {
                        Text("Up").tag(1); Text("Down").tag(0)
                    }
                    Toggle("Blinds Follow Each Other", isOn: Binding(get: { cfg.sync == 1 }, set: { on in change { try await $0.setFollow(on) } }))
                    if let par = cfg.par {
                        Toggle("Move at the Same Time", isOn: Binding(get: { par == 1 }, set: { on in change { try await $0.setSameTime(on) } }))
                    }
                } header: { Text("General") } footer: {
                    Text("Follow Each Other: when you turn one blind's wand by hand, the others go to the same tilt. A blind moved from the app or Apple Home moves alone.\n\nMove at the Same Time: off moves them one after another, which is quieter and easier on the battery.")
                }
                Section {
                    if page.offersAppleHome {
                        Button { openHome() } label: { Label(page.opening ? "Opening Apple Home…" : "Add to Apple Home", systemImage: "homekit") }.disabled(page.opening)
                    }
                    Toggle("Show each blind separately", isOn: Binding(get: { cfg.hksep == 1 }, set: { on in change { try await $0.setHomeSeparate(on) } }))
                } header: { Text("Apple Home") } footer: {
                    if page.onHub { Text("Apple Home sees these blinds through the Tilt Hub. Changing how they are shown can take a minute to appear in Home.") }
                    else {
                        VStack(alignment: .leading, spacing: 6) {
                            Text(page.offersAppleHome ? "Not added to Apple Home yet." : "Added to Apple Home. Changing how blinds are shown restarts the controller.")
                            if page.offersAppleHome { Button("Show the code instead") { openHome(showCode: true) }.font(.footnote).disabled(page.opening) }
                        }
                    }
                }
              }
                Section {
                    ForEach(phones) { p in
                        if p.wait == 1 {
                            VStack(alignment: .leading, spacing: 8) {
                                Text("\(p.name) wants to join").font(.body.weight(.medium))
                                Text("Their iPhone shows the code \(p.code ?? "").").font(.footnote).foregroundStyle(.secondary)
                                if page.owner { Button("Review") { review = JoinAsk(controller: controller, phone: p) }.buttonStyle(.borderedProminent) }
                            }
                        } else {
                            Button { if page.canRename(p) { newName = p.name; renaming = p } } label: {
                                LabeledContent(p.name + (p.me == 1 ? " (this iPhone)" : ""), value: p.owner == 1 ? "Owner" : "Guest").contentShape(Rectangle())
                            }
                            .buttonStyle(.plain)                // names in the normal text color, not as links
                            .swipeActions {
                                if page.canManage(p) {
                                    Button("Remove") { removing = p }.tint(Palette.danger)
                                    Button(p.owner == 1 ? "Make Guest" : "Make Owner") { Task { await page.setRole(p, owner: p.owner != 1) } }.tint(Palette.accent)
                                }
                            }
                            .confirmationDialog("Remove \(p.name)?", isPresented: Binding(get: { removing?.cid == p.cid }, set: { if !$0 { removing = nil } }), titleVisibility: .visible) {
                                Button("Remove", role: .destructive) { Task { await page.revoke(p) } }
                            } message: { Text("That iPhone will no longer control these blinds. It can ask to join again.") }
                        }
                    }
                } header: { Text("People") } footer: {
                    Text(TiltWords.controllerPeopleFooter(owner: page.owner))
                }
                if page.owner { Section { LetSomeoneInRows() } header: { Text("Let Someone In") } }
              if page.owner {
                Section {
                    ForEach(Array(cfg.b.enumerated()), id: \.offset) { i, b in
                        NavigationLink {
                            BlindSettingsView(controller: controller, index: i, blind: b) { await page.load() }
                        } label: {
                            VStack(alignment: .leading, spacing: 2) {
                                Text(b.name)
                                Text(page.blindNote(i, b)).font(.footnote).foregroundStyle(page.blindNeedsSetup(i) ? Palette.warning : .secondary)
                            }
                        }
                    }
                } header: { Text("Blinds") } footer: {
                    Text("One row per port on the controller. A blind moves once its setup is done: tap it, then Start Setup.")
                }
              }
                if page.developerPage(devMode: devMode) { Section {
                    NavigationLink { DeveloperView(controller: controller) } label: { Label("Developer", systemImage: "chevron.left.forwardslash.chevron.right") }
                } }
            } else if problem == nil {
                SlatLoader(label: "Loading settings…").frame(maxWidth: .infinity).padding(.vertical, 24).listRowBackground(Color.clear)
            }
            if controller.state != nil { FirmwareSection(controller: controller) }
            if cfg == nil, problem == nil { Section { HStack(spacing: 10) { SlatLoader(size: 20); Text("Loading…").foregroundStyle(.secondary) } } }
            if let problem { Section { Label(problem, systemImage: "exclamationmark.triangle").foregroundStyle(Palette.warning) } }
            Section {
                Button("Remove from This iPhone", role: .destructive) { confirmRemove = true }
                    .confirmationDialog("Remove this controller from this iPhone?", isPresented: $confirmRemove, titleVisibility: .visible) {
                        if page.owner {
                            Button("Remove and Reset Controller", role: .destructive) { remove(reset: true) }
                            Button("Remove from This iPhone Only", role: .destructive) { remove(reset: false) }
                        } else {
                            Button("Remove", role: .destructive) { remove(reset: false) }
                        }
                    } message: {
                        Text(page.owner ? "Reset makes the controller forget every iPhone, so it can be added again as new. Schedules and blind setup are kept."
                                                     : "The blinds keep working. To use them here again, ask to join again.")
                    }
            }
        }
            .listRowBackground(RowGlass())      // rows are glass over the sky, not solid white
        }
        .skyPage()
        .navigationTitle(controller.state?.name ?? controller.record.name)
        .navigationBarTitleDisplayMode(.inline)
        // Not `.task`: that is canceled whenever the page is rebuilt (picking a room in the side-by-side layout does
        // that), and the canceled request used to be shown as an error with nothing else on the page.
        .onAppear { Task { await page.load() } }
        // Someone asked to join, or a request was answered (here or on the let-in page): show it in People right away.
        .onChange(of: controller.requests) { _, _ in Task { await page.load() } }
        .onChange(of: controller.state?.asks) { _, _ in Task { await page.load() } }
        .refreshable { await model.refresh(); await page.load() }
        .sheet(item: $review, onDismiss: { Task { await page.load() } }) { a in JoinSheet(ask: a) { review = nil }.presentationDetents([.height(480)]) }
        .alert("Name", isPresented: Binding(get: { renaming != nil }, set: { if !$0 { renaming = nil } }), presenting: renaming) { p in
            TextField("Name", text: $newName)
                .onChange(of: newName) { let n = NameRule.limit(newName, bytes: NameRule.phoneBytes); if n != newName { newName = n } }   // stops at what the controller keeps
            Button("Save") { Task { await page.rename(p, to: newName, model: model) } }
            Button("Cancel", role: .cancel) {}
        } message: { p in Text(p.me == 1 ? "What other people see for this iPhone." : "What this iPhone is called in the list.") }
        .sheet(item: $home, onDismiss: { Task { await page.load() } }) { HomeSheet(info: $0).presentationDetents([.large]) }
        .onDisappear { homeTask?.cancel() }
    }

    private func remove(reset: Bool) {
        Task { if await page.remove(reset: reset, from: model) { dismiss() } }     // the Blinds tab goes back to the rooms by itself
    }
    private func change(_ what: @escaping @Sendable (ControllerClient) async throws -> Void) { Task { await page.change(what) } }
    /// Apple's add screen with the code filled in; the code itself only if that can't open (or `showCode`).
    private func openHome(showCode: Bool = false) {
        guard !page.opening else { return }
        page.opening = true
        homeTask = Task { home = await page.openHome(showCode: showCode) }
    }
}

/// A controller's settings page, apart from its layout: what it shows and what each control sends. Settings, setup,
/// Apple Home and managing people are the owners'; a Guest sees the people and can rename only themself.
@MainActor @Observable
final class ControllerSettingsModel {
    let controller: Controller
    var cfg: ControllerConfig?
    var phones: [PhoneKey] = []
    var name = ""
    var problem: String?
    /// Asking for the Apple Home code, or Apple's add screen is open.
    var opening = false
    @ObservationIgnored private var retried = false
    /// How long to wait before the one retry of a canceled read.
    @ObservationIgnored var retryAfter = Duration.milliseconds(300)
    init(controller: Controller) { self.controller = controller }

    var owner: Bool { controller.record.owner }
    /// On a Tilt Hub the app reaches the controller through the hub ("<hub>/c/<id>"), and Apple Home sees its blinds there.
    var onHub: Bool { controller.record.onHub }
    /// Add to Apple Home: only a controller not on a hub and not added yet.
    var offersAppleHome: Bool { !onHub && (controller.state?.hk ?? 0) == 0 }
    /// Rename someone: this iPhone, or anyone for an owner.
    func canRename(_ p: PhoneKey) -> Bool { p.me == 1 || owner }
    /// Remove, and Make Owner or Guest: an owner, on someone else.
    func canManage(_ p: PhoneKey) -> Bool { owner && p.me == 0 }
    /// The Developer page (owners in developer mode of a developer build): its readings, log and restart are the
    /// controller's owner-only commands.
    func developerPage(devMode: Bool, developer: Bool = developerBuild) -> Bool { owner && devMode && developer }

    func blindNote(_ i: Int, _ b: ControllerConfig.Blind) -> String {
        let s = controller.state?.b[safe: i]
        if b.hid == 1 { return "Port \(i + 1) · hidden" }
        if let s, s.seen == 1, s.pres == 0 { return "Port \(i + 1) · nothing plugged in" }
        if blindNeedsSetup(i) { return "Port \(i + 1) · Setup required" }
        return "Port \(i + 1)"
    }
    /// Plugged in (or not yet checked) and shown, but its open and closed positions are not marked.
    func blindNeedsSetup(_ i: Int) -> Bool { controller.state?.b[safe: i]?.needsSetup ?? false }

    func load() async {
        do {
            let c = try await controller.client.config()
            cfg = c; name = c.name; problem = nil
            let list = (try? await controller.people()) ?? []
            withAnimation { phones = list }
        } catch {
            // A request that was canceled is not a fault: try once more instead of showing "canceled".
            let canceled = error is CancellationError || (error as? URLError)?.code == .cancelled
            if canceled { if !retried { retried = true; try? await Task.sleep(for: retryAfter); await load() } }
            else { problem = error.localizedDescription }
        }
        retried = false
    }
    /// The name field stops at what the controller keeps.
    func limitName() { let n = NameRule.limit(name, bytes: NameRule.controllerBytes); if n != name { name = n } }
    /// Done on the name: an empty name is not sent.
    func submitName() {
        let n = NameRule.fit(name, bytes: NameRule.controllerBytes)
        if n.isEmpty { name = cfg?.name ?? ""; return }
        name = n
        Task { await change { try await $0.setName(n) } }
    }
    /// Change a setting on the controller, then read the settings again.
    func change(_ what: @Sendable (ControllerClient) async throws -> Void) async {
        do { try await what(controller.client); await load() } catch { problem = error.localizedDescription }
    }
    func setRole(_ p: PhoneKey, owner: Bool) async {
        do { try await controller.client.makeOwner(cid: p.cid, owner); await load() } catch { problem = error.localizedDescription }
    }
    /// This iPhone's own name changes everywhere (every controller and the Tilt Hub).
    func rename(_ p: PhoneKey, to newName: String, model: AppModel) async {
        let n = NameRule.fit(newName.trimmingCharacters(in: .whitespaces), bytes: NameRule.phoneBytes)
        guard !n.isEmpty else { return }
        if p.me == 1 { model.rename(to: n) }
        do { try await controller.client.rename(cid: p.cid, to: n); await load() } catch { problem = error.localizedDescription }
    }
    func revoke(_ p: PhoneKey) async {
        do {
            let proof = try await controller.client.revoke(cid: p.cid)
            await Cloud.postGone(cid: p.cid, proof: proof)        // so that phone drops these blinds even away from home
            await load()
        } catch { problem = error.localizedDescription }
    }
    /// Off this iPhone; `reset` (owners) also makes the controller forget every iPhone. A reset that did not happen
    /// keeps the controller here (its key is the only way to try again) and says why. Returns whether it was removed.
    func remove(reset: Bool, from model: AppModel) async -> Bool {
        if reset, owner {
            do { try await controller.client.revokeAll() } catch {
                let why = error.localizedDescription
                problem = "The controller was not reset (\(why.hasSuffix(".") ? String(why.dropLast()) : why)). It is still on this iPhone."
                return false
            }
        }
        model.remove(controller)
        return true
    }
    /// Apple's add screen with the code filled in (`start`: HomeSetup.start). Returns the code to show: when that
    /// screen could not open, or when `showCode` asks for it.
    func openHome(showCode: Bool, start: (String, Bool, () async throws -> HomeSetup.Code) async throws -> HomeSetup.Code? = HomeSetup.start) async -> HomeSetup.Code? {
        opening = true; problem = nil
        defer { opening = false }
        do {
            let home = try await start(controller.state?.name ?? controller.record.name, showCode) { try await self.homeCode() }
            if home == nil { await load() }
            return home
        } catch {
            if !Task.isCancelled { problem = error.localizedDescription }    // the page was closed: nothing to say
            return nil
        }
    }
    /// The controller's Apple Home code.
    func homeCode() async throws -> HomeSetup.Code {
        let h = try await controller.client.homeSetupCode()
        return HomeSetup.Code(code: h.code, qr: h.qr)
    }
}

struct QRCode: View {
    let text: String
    var body: some View {
        let f = CIFilter.qrCodeGenerator()
        f.message = Data(text.utf8)
        f.correctionLevel = "M"
        let img = f.outputImage.flatMap { CIContext().createCGImage($0.transformed(by: CGAffineTransform(scaleX: 12, y: 12)), from: $0.extent.applying(CGAffineTransform(scaleX: 12, y: 12))) }
        return Group {
            if let img { Image(decorative: img, scale: 1).interpolation(.none).resizable().scaledToFit() } else { Image(systemName: "qrcode") }
        }
        .padding(14)
        .background(Palette.codeBackground, in: RoundedRectangle(cornerRadius: 18, style: .continuous))
    }
}

/// The code for adding by hand, or from another iPhone: shown when Apple's add screen could not open (with why), or
/// when asked for. (The one-tap way is `HomeSetup.start`.)
struct HomeSheet: View {
    let info: HomeSetup.Code
    @Environment(\.openURL) private var openURL
    @State private var copied = false
    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(spacing: 18) {
                    if let note = info.note { Label(note + " Try adding it by hand below.", systemImage: "exclamationmark.triangle").font(.subheadline).foregroundStyle(Palette.warning) }
                    if info.inHome { Label("The Tilt Hub is in Apple Home already.", systemImage: "checkmark.circle").font(.footnote).foregroundStyle(.secondary) }
                    Text(info.hub ? "When it says \u{201C}Uncertified Accessory\u{201D}, choose Add Anyway. The hub accepts this for the next 15 minutes."
                                  : "When it says \u{201C}Uncertified Accessory\u{201D}, choose Add Anyway. The controller accepts this for the next 10 minutes.")
                        .font(.footnote).foregroundStyle(.secondary).multilineTextAlignment(.center)

                    VStack(spacing: 12) {
                        Text("Add it by hand").font(.subheadline.weight(.semibold)).frame(maxWidth: .infinity, alignment: .leading)
                        Text(info.code).font(.title2.monospacedDigit().weight(.semibold)).textSelection(.enabled)
                        HStack(spacing: 10) {
                            Button { UIPasteboard.general.string = info.code.filter(\.isNumber); copied = true } label: { Label(copied ? "Copied" : "Copy Code", systemImage: copied ? "checkmark" : "doc.on.doc").frame(maxWidth: .infinity) }
                            Button { if let u = URL(string: "com.apple.home://") { openURL(u) } } label: { Label("Open Home", systemImage: "arrow.up.forward.app").frame(maxWidth: .infinity) }
                        }
                        .buttonStyle(.bordered)
                        Text(info.hub ? "In Home tap +, Add Accessory, More Options, tap \u{201C}My Accessory Isn\u{2019}t Shown Here\u{201D} and paste the code."
                                      : "In Home tap +, Add Accessory, More Options. Pick this controller, or tap \u{201C}My Accessory Isn\u{2019}t Shown Here\u{201D} and paste the code.")
                            .font(.footnote).foregroundStyle(.secondary).frame(maxWidth: .infinity, alignment: .leading)
                    }
                    .padding(16).background(Palette.surface, in: RoundedRectangle(cornerRadius: 18, style: .continuous))

                    VStack(spacing: 10) {
                        Text("From another iPhone or iPad").font(.subheadline.weight(.semibold)).frame(maxWidth: .infinity, alignment: .leading)
                        QRCode(text: info.qr).frame(maxWidth: 170)
                        Text("Point its camera at this code.").font(.footnote).foregroundStyle(.secondary)
                    }
                    .padding(16).frame(maxWidth: .infinity).background(Palette.surface, in: RoundedRectangle(cornerRadius: 18, style: .continuous))
                }
                .padding()
            }
            .navigationTitle("Add to Apple Home").navigationBarTitleDisplayMode(.inline)
            .sensoryFeedback(.success, trigger: copied)
        }
    }
}

struct BlindSettingsView: View {
    let controller: Controller
    let index: Int
    @State var blind: ControllerConfig.Blind
    let reload: () async -> Void
    @State private var name = ""
    @State private var settingUp = false

    var body: some View {
        Form {
            Group {
            Section("Name") {
                TextField("Name", text: $name).submitLabel(.done)
                    .onChange(of: name) { let n = NameRule.limit(name, bytes: NameRule.blindBytes); if n != name { name = n } }   // stops at what the controller keeps
                    .onSubmit { let n = NameRule.fit(name, bytes: NameRule.blindBytes); name = n; change { try await $0.setBlindName(blind: index, n) } }
            }
            Section {
                Toggle("Show this blind", isOn: Binding(get: { blind.hid == 0 }, set: { shown in blind.hid = shown ? 0 : 1; change { try await $0.setHidden(blind: index, !shown) } }))
            } footer: { Text("Turn off for a port with nothing plugged in.") }
            Section {
                Button("Start Setup", systemImage: "slider.horizontal.below.rectangle") { settingUp = true }
            } footer: { Text("Setup saves where this blind is closed up, open, and closed down. Its first move after that checks which way the motor turns.") }
        }
            .listRowBackground(RowGlass())      // rows are glass over the sky, not solid white
        }
        .skyPage()
        .navigationTitle(blind.name).navigationBarTitleDisplayMode(.inline)
        .onAppear { name = blind.name }
        .fullScreenCover(isPresented: $settingUp) { SetupWizard(controller: controller, index: index, name: blind.name) }
    }
    private func change(_ what: @escaping (ControllerClient) async throws -> Void) {
        Task { try? await what(controller.client); await reload() }
    }
}
