// Adding a controller: a brand-new one over Bluetooth, or one already on your Tilt Hub. A controller that has an owner
// is asked to let this phone join; the owner lets it in from their Tilt app.
import SwiftUI

struct AddControllerSheet: View {
    @Environment(AppModel.self) private var model
    @Environment(Discovery.self) private var discovery
    @Environment(HubWatch.self) private var hub
    @Environment(\.dismiss) private var dismiss
    @State private var busy = false
    @State private var problem: String?
    @State private var ble = BleSetup()
    /// The controller this phone just asked to join: the sheet shows the request in place of the list.
    @State private var asked: FoundController?

    var body: some View {
        NavigationStack {
            Form {
            if let asked { RequestSent(name: asked.name, progress: model.joinProgress(asked.id)) { dismiss() } }
            else {
            Group {
                // Not yours yet. A controller announced through the hub counts only if the hub has heard from it (a phone
                // remembers announcements for a while after a reset).
                let fresh = AddDevice.fresh(discovery.found, mine: model.controllers + model.waiting, hub: hub.info)
                Section {
                    let line = AddDevice.hubLine(status: hub.status, owner: hub.isOwner, answering: hub.answering)
                    Label(line.text, systemImage: line.symbol).foregroundStyle(line.tone == .good ? Palette.good : line.tone == .warning ? Palette.warning : line.tone == .quiet ? Color.secondary : Color.primary)
                } header: { Text("Tilt Hub") } footer: {
                    Text(hub.isOwner ? "New controllers join through it: pick one below." : "Controllers connect through a Tilt Hub. Plug it in, keep this iPhone on the same Wi-Fi, and connect to it from the Blinds page.")
                }
                Section {
                    if let p = ble.problem { Label(p, systemImage: "exclamationmark.triangle").foregroundStyle(Palette.warning) }
                    else if ble.found.isEmpty { Label("Looking for new controllers…", systemImage: "dot.radiowaves.left.and.right").foregroundStyle(.secondary) }
                    ForEach(ble.found) { d in
                        NavigationLink(value: d) { Label("Blinds Controller", systemImage: "blinds.horizontal.closed") }
                    }
                } header: { Text("New, over Bluetooth") } footer: {
                    Text("A new controller can be added in its first 15 minutes after it is plugged in. If yours is not listed, unplug it and plug it back in.")
                }
                Section {
                    if fresh.isEmpty { Label(hub.answering == true ? "None waiting to be added" : "Looking on your Tilt Hub…", systemImage: "dot.radiowaves.left.and.right").foregroundStyle(.secondary) }
                    ForEach(fresh) { f in
                        Button { add(f) } label: {
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(f.name).foregroundStyle(.primary)
                                    Text(f.owned ? "Tap to ask its owner to let you in" : "New: add it over Bluetooth, above").font(.footnote).foregroundStyle(.secondary)
                                }
                                Spacer()
                                if busy { SlatLoader(size: 20) } else if f.owned { Text("Ask to Join").fontWeight(.medium) }
                            }
                        }
                        .disabled(busy || !f.owned)          // a new controller's first owner pairs over Bluetooth only
                    }
                } header: { Text("Already on your Tilt Hub") }
                if AddDevice.offersDemo(hasDemo: model.hasDemo, hub: hub.record) {
                    Section {
                        Button("Try the Demo", systemImage: "play.rectangle") { model.addDemo(); dismiss() }
                    } footer: { Text("A pretend room with three blinds, to see how Tilt works before you have a controller. Remove it in Settings.") }
                }
                if busy { Section { HStack(spacing: 12) { SlatLoader(size: 20); ProgressWords(steps: ["Reaching it through the Tilt Hub…", "Making a key for this iPhone…", "It checks in about once a second: one moment…", "Almost there…"]) } } }
                if let problem { Section { Label(problem, systemImage: "exclamationmark.triangle").foregroundStyle(Palette.warning) } }
                Section { ShareTiltButton() } footer: { Text("Send the app to someone you live with. They ask to join from their own iPhone.") }
            }
            }
        }
            .navigationDestination(for: BleSetup.Found.self) { d in BluetoothSetupView(ble: ble, device: d, hub: hub, model: model) { dismiss() } }
            .onAppear { ble.start(); hub.start() }
            .navigationTitle("Add a New Device")
            .navigationBarTitleDisplayMode(.inline)
            // Once the request is out, closing does not take it back: Cancel becomes Done.
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button(asked == nil ? "Cancel" : "Done") { dismiss() } } }
            .onChange(of: asked.map { model.joinProgress($0.id) }) { _, p in if p == .gone { dismiss() } }   // taken back
        }
        .onDisappear { ble.stop() }                      // when the whole sheet closes
    }

    private func add(_ f: FoundController) {
        busy = true; problem = nil
        Task {
            defer { busy = false }
            do {
                try await model.add(host: f.host); hub.justAdded()
                if case .waiting = model.joinProgress(f.id) { asked = f } else { dismiss() }
            } catch { problem = error.localizedDescription }
        }
    }
}

/// What the Add sheet shows, apart from its layout. Only the hub's owner adds controllers.
enum AddDevice {
    enum Tone { case plain, good, warning, quiet }
    /// The Tilt Hub line: where this iPhone stands with the hub.
    static func hubLine(status: HubWatch.Status, owner: Bool, answering: Bool?) -> (text: String, symbol: String, tone: Tone) {
        switch status {
        case .connected where owner:
            answering == false ? ("Your Tilt Hub is unreachable", "exclamationmark.triangle", .warning) : ("Connected to your Tilt Hub", "checkmark.circle.fill", .good)
        case .connected: ("Only the hub's owner can add controllers", "lock", .plain)
        case .waiting: ("Waiting for the hub's owner to let you in", "hourglass", .plain)
        case .newHub, .someoneElses: ("Connect to the Tilt Hub first, on the Blinds page", "point.3.connected.trianglepath.dotted", .plain)
        case .none: ("Looking for a Tilt Hub…", "point.3.connected.trianglepath.dotted", .quiet)
        }
    }
    /// Found controllers not on this phone yet. One announced through the hub counts only if the hub has heard from it
    /// (a phone remembers announcements for a while after a reset).
    @MainActor static func fresh(_ found: [FoundController], mine: [Controller], hub info: HubInfo?) -> [FoundController] {
        let live = Set((info?.c ?? []).filter { $0.seenS >= 0 && !$0.notResponding }.map(\.id))
        return found.filter { f in !mine.contains { $0.id == f.id } && (!f.host.contains(ControllerRecord.hubPath) || live.contains(f.id)) }
    }
    /// Try the Demo: with a Tilt Hub there is real hardware to set up.
    static func offersDemo(hasDemo: Bool, hub: HubRecord?) -> Bool { !hasDemo && hub == nil }
}

/// After Ask to Join: the request went out, the code to compare with the owner's phone, and what happens next.
private struct RequestSent: View {
    let name: String
    let progress: JoinProgress
    let done: () -> Void
    var body: some View {
        Section {
            VStack(alignment: .leading, spacing: 10) {
                Text(name).font(.title3.weight(.semibold))
                switch progress {
                case .waiting(let code):
                    JoinWaitingLines(code: code)
                    Text("This request stays on the Blinds page until they answer.").font(.footnote).foregroundStyle(.secondary)
                case .approved: Label("You are in.", systemImage: "checkmark.circle.fill").foregroundStyle(Palette.good)
                case .declined: Label("The owner declined your request.", systemImage: "xmark.circle").foregroundStyle(Palette.warning)
                case .gone: EmptyView()
                }
            }
            .padding(.vertical, 4)
        } header: { Text("Request Sent") }
        Section { Button { done() } label: { Text("Done").frame(maxWidth: .infinity) }.buttonStyle(.borderedProminent).controlSize(.large) }
            .listRowBackground(Color.clear).listRowInsets(EdgeInsets())
    }
}
