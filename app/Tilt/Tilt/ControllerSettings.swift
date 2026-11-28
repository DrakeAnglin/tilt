// One controller's settings: general options, Apple Home, people, its blinds, firmware.
import CoreImage.CIFilterBuiltins
import SwiftUI

struct ControllerSettingsView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss
    let controller: Controller
    @State private var cfg: ControllerConfig?
    @State private var phones: [PhoneKey] = []
    @State private var name = ""
    @State private var removing: PhoneKey?
    @State private var review: JoinAsk?
    @State private var renaming: PhoneKey?
    @State private var newName = ""
    @State private var home: HomeSetup.Code?
    @State private var opening = false             // asking for the code / Apple's add screen is open
    @State private var homeTask: Task<Void, Never>?
    @State private var problem: String?
    @State private var confirmRemove = false
    @State private var retried = false
    @AppStorage(Prefs.devMode) private var devMode = false

    /// On a Tilt Hub the app reaches the controller through the hub ("<hub>/c/<id>"), and Apple Home sees its blinds there.
    private var onHub: Bool { controller.record.onHub }

    var body: some View {
        List {
            Group {
            if !controller.record.owner { Section { Label("You can open and close these blinds. Only an owner can change settings.", systemImage: "lock") } }
            if controller.needsUpdate { Section { FirmwareNotice(controller: controller) } }
            if let cfg {
              if controller.record.owner {       // settings, setup and Apple Home are the owners'
                Section {
                    TextField("Name", text: $name).submitLabel(.done)
                        .onChange(of: name) { let n = NameRule.limit(name, bytes: NameRule.controllerBytes); if n != name { name = n } }   // stops at what the controller keeps
                        .onSubmit {
                            let n = NameRule.fit(name, bytes: NameRule.controllerBytes)
                            if n.isEmpty { name = cfg.name; return }                // an empty name is not sent
                            name = n; change { try await $0.setName(n) }
                        }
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
                    if !onHub && (controller.state?.hk ?? 0) == 0 {
                        Button { openHome() } label: { Label(opening ? "Opening Apple Home…" : "Add to Apple Home", systemImage: "homekit") }.disabled(opening)
                    }
                    Toggle("Show each blind separately", isOn: Binding(get: { cfg.hksep == 1 }, set: { on in change { try await $0.setHomeSeparate(on) } }))
                } header: { Text("Apple Home") } footer: {
                    if onHub { Text("Apple Home sees these blinds through the Tilt Hub. Changing how they are shown can take a minute to appear in Home.") }
                    else {
                        VStack(alignment: .leading, spacing: 6) {
                            Text((controller.state?.hk ?? 0) > 0 ? "Added to Apple Home. Changing how blinds are shown restarts the controller." : "Not added to Apple Home yet.")
                            if (controller.state?.hk ?? 0) == 0 { Button("Show the code instead") { openHome(showCode: true) }.font(.footnote).disabled(opening) }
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
                                if controller.record.owner { Button("Review") { review = JoinAsk(controller: controller, phone: p) }.buttonStyle(.borderedProminent) }
                            }
                        } else {
                            Button { if p.me == 1 || controller.record.owner { newName = p.name; renaming = p } } label: {
                                LabeledContent(p.name + (p.me == 1 ? " (this iPhone)" : ""), value: p.owner == 1 ? "Owner" : "Guest").contentShape(Rectangle())
                            }
                            .buttonStyle(.plain)                // names in the normal text color, not as links
                            .swipeActions {
                                if controller.record.owner && p.me == 0 {
                                    Button("Remove") { removing = p }.tint(Palette.danger)
                                    Button(p.owner == 1 ? "Make Guest" : "Make Owner") { setRole(p, owner: p.owner != 1) }.tint(Palette.accent)
                                }
                            }
                            .confirmationDialog("Remove \(p.name)?", isPresented: Binding(get: { removing?.cid == p.cid }, set: { if !$0 { removing = nil } }), titleVisibility: .visible) {
                                Button("Remove", role: .destructive) { revoke(p) }
                            } message: { Text("That iPhone will no longer control these blinds. It can ask to join again.") }
                        }
                    }
                } header: { Text("People") } footer: {
                    Text("Tap a name to change it. To add someone: on your home Wi-Fi, they open Tilt and ask to join the Tilt Hub. You let them in on the hub." + (controller.record.owner ? " Swipe left on someone to remove them or change their role." : ""))
                }
              if controller.record.owner {
                Section {
                    ForEach(Array(cfg.b.enumerated()), id: \.offset) { i, b in
                        NavigationLink {
                            BlindSettingsView(controller: controller, index: i, blind: b) { await load() }
                        } label: {
                            VStack(alignment: .leading, spacing: 2) {
                                Text(b.name)
                                Text(blindNote(i, b)).font(.footnote).foregroundStyle(blindNeedsSetup(i) ? Palette.warning : .secondary)
                            }
                        }
                    }
                } header: { Text("Blinds") } footer: {
                    Text("One row per port on the controller. A blind moves once its setup is done: tap it, then Start Setup.")
                }
              }
                if devMode && developerBuild { Section {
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
                        if controller.record.owner {
                            Button("Remove and Reset Controller", role: .destructive) { remove(reset: true) }
                            Button("Remove from This iPhone Only", role: .destructive) { remove(reset: false) }
                        } else {
                            Button("Remove", role: .destructive) { remove(reset: false) }
                        }
                    } message: {
                        Text(controller.record.owner ? "Reset makes the controller forget every iPhone, so it can be added again as new. Schedules and blind setup are kept."
                                                     : "The blinds keep working. To use them here again you will need a new sharing code.")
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
        .onAppear { Task { await load() } }
        // Someone asked to join, or a request was answered (here or on the let-in page): show it in People right away.
        .onChange(of: controller.requests) { _, _ in Task { await load() } }
        .onChange(of: controller.state?.asks) { _, _ in Task { await load() } }
        .refreshable { await load() }
        .sheet(item: $review, onDismiss: { Task { await load() } }) { a in JoinSheet(ask: a) { review = nil }.presentationDetents([.height(480)]) }
        .alert("Name", isPresented: Binding(get: { renaming != nil }, set: { if !$0 { renaming = nil } }), presenting: renaming) { p in
            TextField("Name", text: $newName)
                .onChange(of: newName) { let n = NameRule.limit(newName, bytes: NameRule.phoneBytes); if n != newName { newName = n } }   // stops at what the controller keeps
            Button("Save") { rename(p) }
            Button("Cancel", role: .cancel) {}
        } message: { p in Text(p.me == 1 ? "What other people see for this iPhone." : "What this iPhone is called in the list.") }
        .sheet(item: $home, onDismiss: { Task { await load() } }) { HomeSheet(info: $0).presentationDetents([.large]) }
        .onDisappear { homeTask?.cancel() }
    }

    private func remove(reset: Bool) {
        Task {
            if reset { try? await controller.client.revokeAll() }
            model.remove(controller)                 // the Blinds tab goes back to the rooms by itself
            dismiss()
        }
    }

    private func blindNote(_ i: Int, _ b: ControllerConfig.Blind) -> String {
        let s = controller.state?.b[safe: i]
        if b.hid == 1 { return "Port \(i + 1) · hidden" }
        if let s, s.seen == 1, s.pres == 0 { return "Port \(i + 1) · nothing plugged in" }
        if blindNeedsSetup(i) { return "Port \(i + 1) · Setup required" }
        return "Port \(i + 1)"
    }
    /// Plugged in (or not yet checked) and shown, but its open and closed positions are not marked.
    private func blindNeedsSetup(_ i: Int) -> Bool { controller.state?.b[safe: i]?.needsSetup ?? false }
    private func load() async {
        do {
            let c = try await controller.client.config()
            cfg = c; name = c.name; problem = nil
            let list = (try? await controller.people()) ?? []
            withAnimation { phones = list }
        } catch {
            // A request that was canceled is not a fault: try once more instead of showing "canceled".
            let canceled = error is CancellationError || (error as? URLError)?.code == .cancelled
            if canceled { if !retried { retried = true; try? await Task.sleep(for: .milliseconds(300)); await load() } }
            else { problem = error.localizedDescription }
        }
        retried = false
    }
    /// Change a setting on the controller, then read the settings again.
    private func change(_ what: @escaping (ControllerClient) async throws -> Void) {
        Task {
            do { try await what(controller.client); await load() } catch { problem = error.localizedDescription }
        }
    }
    private func setRole(_ p: PhoneKey, owner: Bool) {
        Task { do { try await controller.client.makeOwner(cid: p.cid, owner); await load() } catch { problem = error.localizedDescription } }
    }
    private func rename(_ p: PhoneKey) {
        let n = NameRule.fit(newName.trimmingCharacters(in: .whitespaces), bytes: NameRule.phoneBytes)
        guard !n.isEmpty else { return }
        if p.me == 1 { model.rename(to: n) }             // this iPhone: everywhere (every controller and the Tilt Hub)
        Task { do { try await controller.client.rename(cid: p.cid, to: n); await load() } catch { problem = error.localizedDescription } }
    }
    private func revoke(_ p: PhoneKey) {
        Task {
            do {
                let proof = try await controller.client.revoke(cid: p.cid)
                await Cloud.postGone(cid: p.cid, proof: proof)        // so that phone drops these blinds even away from home
                await load()
            } catch { problem = error.localizedDescription }
        }
    }
    /// Apple's add screen with the code filled in; the code itself only if that can't open (or `showCode`).
    private func openHome(showCode: Bool = false) {
        guard !opening else { return }
        opening = true; problem = nil
        homeTask = Task {
            defer { opening = false }
            do {
                home = try await HomeSetup.start(name: controller.state?.name ?? controller.record.name, showCode: showCode) {
                    let h = try await controller.client.homeSetupCode()
                    return HomeSetup.Code(code: h.code, qr: h.qr)
                }
                if home == nil { await load() }
            } catch { if !Task.isCancelled { problem = error.localizedDescription } }   // the page was closed: nothing to say
        }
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
