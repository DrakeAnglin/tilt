// The Tilt Hub page (Settings): the hub itself and every controller on it, from what the hub knows. Looking at it
// wakes no controller.
import SwiftUI

struct HubView: View {
    @Environment(HubWatch.self) private var hub
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss
    @State private var home: HomeSetup.Code?
    @State private var opening = false             // asking for the code / Apple's add screen is open
    @State private var homeTask: Task<Void, Never>?
    @State private var alexa: AlexaCode?
    @State private var askingAlexa = false
    @State private var problem: String?
    @State private var confirmLeave = false
    @State private var removing: PhoneKey?
    @State private var letting: PhoneKey?          // the Let In sheet: a request, or someone already in (role and rooms)

    var body: some View {
        List {
            Group {
                if let i = hub.info {
                    Section {
                        LabeledContent("Status", value: hub.statusWord)
                        LabeledContent("Address", value: i.ip)
                        if i.wifi != 0 { LabeledContent("Wi-Fi signal", value: Self.signal(i.wifi)) }
                        LabeledContent("Thread channel", value: "\(i.ch)")
                        HubFirmwareRow(fw: i.fw, owner: hub.isOwner)
                        LabeledContent("Running for", value: Self.span(i.up))
                    } header: { Text("Tilt Hub") }
                    Section {
                        IntegrationRow(icon: "homekit", tint: .orange, name: "Apple Home",
                                       detail: hub.inHome ? "Home app, Siri and Control Center" : "Add the hub once: every blind shows up",
                                       added: hub.inHome, busy: opening, canAdd: hub.isOwner) { openHome() }
                            .contextMenu { if hub.isOwner && !hub.inHome { Button("Show the Code Instead", systemImage: "number") { openHome(showCode: true) } } }
                        IntegrationRow(icon: "mic.fill", tint: alexaTint, name: "Alexa",
                                       detail: hub.inAlexa ? "Say \u{201C}Alexa, open\u{201D} and a blind\u{2019}s name" : "Open and close the blinds with your Echo",
                                       added: hub.inAlexa, busy: askingAlexa, canAdd: hub.isOwner) { addAlexa() }
                            .contextMenu { if hub.isOwner && hub.inAlexa { Button("Add to Another Alexa Home", systemImage: "plus") { addAlexa() } } }
                    } header: { Text("Integrations") } footer: {
                        VStack(alignment: .leading, spacing: 6) {
                            Text(hub.isOwner && !(hub.inHome && hub.inAlexa)
                                 ? "Use one or both: they work side by side. To take the hub out of one, remove it in that app."
                                 : "To take the hub out of one, remove it in that app.")
                            if hub.isOwner && !hub.inHome { Button("Show the Apple Home code instead") { openHome(showCode: true) }.font(.footnote).disabled(opening) }
                        }
                    }
                    Section {
                        if !i.new.isEmpty {
                            Label("\(i.new.count) new controller\(i.new.count == 1 ? "" : "s") nearby, waiting for setup", systemImage: "sparkles")
                        }
                        if i.c.isEmpty { Text("No controllers yet.").foregroundStyle(.secondary) }
                        ForEach(i.c) { m in
                            if let c = model.controllers.first(where: { $0.id == m.id }) {
                                NavigationLink { ControllerSettingsView(controller: c) } label: { MemberRow(m: m) }
                            } else { MemberRow(m: m) }
                        }
                    } header: { Text("Controllers") } footer: {
                        Text("What each controller last told the hub. Tap one for its settings.")
                    }
                    Section {
                        ForEach(people) { p in
                            VStack(alignment: .leading, spacing: 6) {
                                LabeledContent(p.name + (p.me == 1 ? " (this iPhone)" : ""), value: p.wait == 1 ? "Asks to join" : p.owner == 1 ? "Owner" : "Guest")
                                if p.wait == 1, hub.isOwner {
                                    Text("Their iPhone shows the code \(p.code ?? ""). Let them in if it matches.").font(.footnote).foregroundStyle(.secondary)
                                    HStack {
                                        Button("Let In") { letting = p }.buttonStyle(.borderedProminent)
                                        Button("Decline") { act { try await hub.decline(cid: p.cid) } }.buttonStyle(.bordered)
                                    }
                                }
                            }
                            .contentShape(Rectangle())
                            .onTapGesture { if hub.isOwner && p.me == 0 && p.wait != 1 { letting = p } }     // their role and rooms
                            .swipeActions {
                                if hub.isOwner && p.me == 0 && p.wait != 1 { Button("Remove") { removing = p }.tint(Palette.danger) }
                            }
                            .confirmationDialog("Remove \(p.name) from the Tilt Hub?", isPresented: Binding(get: { removing?.cid == p.cid }, set: { if !$0 { removing = nil } }), titleVisibility: .visible) {
                                Button("Remove", role: .destructive) { act { try await hub.client().revoke(cid: p.cid) } }
                            }
                        }
                    } header: { Text("People") } footer: {
                        Text("To add someone: on your home Wi-Fi, they open Tilt and tap Ask to Join on the Tilt Hub. You let them in here, as an owner or a guest, and they get its blinds." + (hub.isOwner ? " Tap someone to change their role or rooms; swipe left to remove them." : ""))
                    }
                    .sheet(item: $letting) { HubLetInSheet(plan: HubLetIn(person: $0, controllers: i.c)) }
                    Section {
                        ForEach(HubLight.all, id: \.what) { l in
                            HStack(spacing: 12) {
                                Circle().fill(l.color).overlay(Circle().stroke(.secondary.opacity(0.4), lineWidth: 1)).frame(width: 14, height: 14)
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(l.look).font(.subheadline.weight(.semibold))
                                    Text(l.what).font(.footnote).foregroundStyle(.secondary)
                                }
                            }
                            .accessibilityElement(children: .combine)
                        }
                    } header: { Text("The Hub's Light") } footer: {
                        Text("The light is off when all is well. Only one shows at a time: the most urgent.")
                    }
                    if let problem { Section { Label(problem, systemImage: "exclamationmark.triangle").foregroundStyle(Palette.warning) } }
                    Section {
                        Button("Remove Tilt Hub", role: .destructive) { confirmLeave = true }
                            .disabled(hub.everyone == nil)          // the choices depend on who else is in
                            .confirmationDialog("Remove the Tilt Hub?", isPresented: $confirmLeave, titleVisibility: .visible) {
                                if soleOwner {
                                    Button("Remove and Reset the Tilt Hub's People", role: .destructive) { act { try await hub.resetPeople(); dismiss() } }
                                    Button("Remove from This iPhone Only", role: .destructive) { hub.forgetHere(); dismiss() }
                                } else {
                                    Button("Leave the Tilt Hub", role: .destructive) { act { try await hub.leave(); dismiss() } }
                                }
                            } message: {
                                Text(soleOwner ? "You are the hub's only owner. Reset its people: it forgets every phone and the next one to connect becomes its owner (its controllers, blinds and Apple Home stay). Or remove it from this iPhone only: the hub still counts you as its owner, and nobody can get in without resetting it."
                                               : "The hub forgets this iPhone. Its other people keep it. You can ask to join again.")
                            }
                    }
                    Section {
                        Text("Hold the hub's BOOT button (only that one, not RST) for 10 seconds: its light blinks slowly, then fast when it resets. It forgets Apple Home, its Thread network, its controllers and their backups, and starts again. Then remove the old Tilt Hub in the Home app, add it again (Apple Home, above), and add each controller again.")
                            .font(.footnote).foregroundStyle(.secondary)
                    } header: { Text("Reset the Tilt Hub") }

                } else {
                    Section { HStack(spacing: 12) { SlatLoader(size: 22); Text("Asking the Tilt Hub…") } }
                }
            }
            .listRowBackground(RowGlass())
        }
        .skyPage()
        .navigationTitle("Tilt Hub")
        .refreshable { await load() }
        .task { await load() }
        .sheet(item: $home, onDismiss: { Task { await load() } }) { HomeSheet(info: $0).presentationDetents([.large]) }
        .sheet(item: $alexa, onDismiss: { Task { await load() } }) { AlexaSheet(info: $0).presentationDetents([.large]) }
        .onDisappear { homeTask?.cancel() }
    }
    /// This iPhone is the hub's only owner (leaving would leave the hub with nobody to let people in).
    private var soleOwner: Bool { hub.isOwner && !people.contains { $0.me == 0 && $0.owner == 1 && $0.wait != 1 } }
    private var people: [PhoneKey] { hub.everyone ?? [] }
    /// Also looks in Apple Home itself, so "Added" is right even after the hub was removed in the Home app (iOS asks
    /// for Home access the first time).
    private func load() async { AppleHomes.shared.start(); await AppleHomes.shared.ready(); await hub.refresh() }
    private func act(_ f: @escaping () async throws -> Void) {
        problem = nil
        Task { do { try await f(); await load() } catch { problem = error.localizedDescription } }
    }
    /// Apple's add screen with the code filled in; the code itself only if that can't open (or `showCode`).
    private func openHome(showCode: Bool = false) {
        guard !opening else { return }
        opening = true; problem = nil
        homeTask = Task {
            defer { opening = false }
            do {
                home = try await HomeSetup.start(name: "Tilt Hub", showCode: showCode) {
                    let h = try await hub.client().homeCode()
                    return .init(code: h.code, qr: h.qr, hub: true, inHome: hub.inHome)
                }
                if home == nil { await load() }
            } catch { if !Task.isCancelled { problem = error.localizedDescription } }   // the page was closed: nothing to say
        }
    }
    /// A one-time code from the hub, then the sheet with it and the steps in the Alexa app.
    private func addAlexa() {
        guard !askingAlexa else { return }
        askingAlexa = true; problem = nil
        Task {
            defer { askingAlexa = false }
            do {
                let s = try await hub.client().shareCode()
                alexa = AlexaCode(code: s.code, mins: s.mins, first: s.first)
            } catch { problem = error.localizedDescription }
        }
    }
    static func signal(_ dbm: Int) -> String { "\(dbm) dBm (\(dbm > -60 ? "strong" : dbm > -75 ? "good" : dbm > -85 ? "weak" : "very weak"))" }
    static func span(_ s: Int) -> String { s < 3600 ? "\(s / 60) min" : s < 86400 ? "\(s / 3600) h" : "\(s / 86400) d" }
}

/// What the hub's status light means (the hub's statusTask in firmware/tilt_hub/main/hub.cpp: keep them the same).
/// Most urgent first.
private struct HubLight {
    let color: Color, look: String, what: String
    static let all: [HubLight] = [
        .init(color: .white, look: "Blinking white", what: "Factory reset: the BOOT button is held."),
        .init(color: .blue, look: "Blinking blue", what: "Being added to Apple Home or Alexa right now."),
        .init(color: .red, look: "Flashing red", what: "A problem: the hub has no Wi-Fi or Thread network, its Matter (Apple Home) side is not running, or a controller has not checked in for 30 minutes."),
        .init(color: .purple, look: "Blinking purple", what: "Installing an update, its own or a controller's."),
        .init(color: .blue, look: "Solid blue", what: "Ready to be added to Apple Home or Alexa."),
        .init(color: .green, look: "Solid green", what: "A new controller is nearby, waiting for setup in Tilt."),
        .init(color: .yellow, look: "Slow yellow blink", what: "A controller's battery is too low to move its blinds."),
    ]
}

/// One controller on the hub: name, battery and last check-in; signal only when it is worth knowing about.
private struct MemberRow: View {
    let m: HubInfo.Member
    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            HStack {
                Text(m.name).font(.body.weight(.medium))
                Spacer()
                if m.notResponding { Label("Not responding", systemImage: "exclamationmark.triangle.fill").font(.footnote).foregroundStyle(Palette.warning) }
            }
            Text(line).font(.footnote).foregroundStyle(.secondary)
            if let r = m.signal, r <= -85 { Text("Weak signal: move the hub closer.").font(.footnote).foregroundStyle(Palette.warning) }
            if m.hubWaiting { Text("Connecting the hub to this controller…").font(.footnote).foregroundStyle(.secondary) }
        }
        .padding(.vertical, 2)
    }
    private var line: String {
        var parts: [String] = []
        if m.pct >= 0 {
            parts.append("Battery \(m.pct)%")
            if let s = TiltWords.powerSource(charging: m.chg == 1, src: m.src) { parts.append(s) }
        }
        if m.seenS >= 0 { parts.append(m.seenS < 90 ? "checked in just now" : "checked in \(HubView.span(m.seenS)) ago") }
        if m.signal == nil { parts.append("not on the hub's network") }
        return parts.joined(separator: " · ")
    }
}

/// The hub's firmware: "Latest", or (owners) an update from the release list.
private struct HubFirmwareRow: View {
    @Environment(HubWatch.self) private var hub
    let fw: String
    let owner: Bool
    @State private var busy: String?
    @State private var problem: String?
    private var updates: FirmwareUpdates { .shared }
    var body: some View {
        let next = updates.hub.flatMap { Api.version(fw).lexicographicallyPrecedes(Api.version($0.version)) ? $0 : nil }
        HStack {
            Text("Firmware").lineLimit(1)
            Spacer(minLength: 8)
            Text(fw).foregroundStyle(.secondary)
            if next == nil && updates.hub != nil {
                HStack(spacing: 3) { Image(systemName: "checkmark.circle.fill"); Text("Latest") }
                    .font(.footnote.weight(.semibold)).foregroundStyle(Palette.good).lineLimit(1).fixedSize()
            }
        }
        .task { await updates.check() }
        if owner, let next {
            Button { update(next) } label: {
                HStack { Label("Update Tilt Hub to \(next.version)", systemImage: "arrow.down.circle"); Spacer(); if busy != nil { SlatLoader(size: 18) } }
            }.disabled(busy != nil)
            if let busy { Text(busy).font(.footnote).foregroundStyle(.secondary) }
            if let problem { Label(problem, systemImage: "exclamationmark.triangle").font(.footnote).foregroundStyle(Palette.warning) }
        }
    }
    private func update(_ r: FirmwareRelease) {
        busy = "Downloading…"; problem = nil
        Task {
            defer { busy = nil }
            do {
                guard let host = hub.record?.host else { throw TiltError("This iPhone is not connected to the Tilt Hub.") }
                for try await s in try FirmwareUpdates.installer().updateHub(to: r, hubHost: host) {
                    switch s {
                    case .downloading: busy = "Downloading…"
                    case .sending: busy = "Sending it to the Tilt Hub…"
                    case .restarting: busy = "The Tilt Hub is restarting…"
                    case .done: await hub.restarted()
                    }
                }
            } catch { problem = error.localizedDescription }
        }
    }
}
