// Layout only: the Tilt Hub's Let In sheet, its Let In and Decline buttons, and the welcome card on the Blinds page.
// Their rules are Shared/HubLetIn.swift and Shared/HubWelcome.swift (tested on the Mac); the words are Shared/Words.swift.
import SwiftUI

/// Let a person into the Tilt Hub (from the Blinds page card or the hub's People list), or change one who is in.
struct HubLetInSheet: View {
    @Environment(HubWatch.self) private var hub
    @Environment(\.dismiss) private var dismiss
    @State var plan: HubLetIn
    @State private var busy = false
    @State private var problem: String?

    var body: some View {
        NavigationStack {
            Form {
                if !plan.changing {
                    Section {
                        Text(plan.person.code ?? "").font(.system(size: 40, weight: .bold, design: .rounded).monospacedDigit()).kerning(6)
                            .frame(maxWidth: .infinity)
                    } footer: { Text(TiltWords.sameCode) }
                }
                Section {
                    Picker("Role", selection: $plan.role) {
                        Text("Owner").tag(HubLetIn.Role?.some(.owner))
                        Text("Guest").tag(HubLetIn.Role?.some(.guest))
                    }
                    .pickerStyle(.inline).labelsHidden()
                } footer: { if let line = plan.roleLine { Text(line) } }
                if plan.showsRooms {
                    Section(TiltWords.rooms) {
                        ForEach($plan.rooms) { $r in Toggle(r.name, isOn: $r.ticked) }
                    }
                }
                if let problem { Section { Label(problem, systemImage: "exclamationmark.triangle").foregroundStyle(Palette.warning) } }
            }
            .navigationTitle(plan.changing ? plan.person.name : TiltWords.asksToJoin(plan.person.name))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) {
                    Button(plan.changing ? "Save" : TiltWords.letIn) { run() }.disabled(!plan.canGo || busy)
                }
            }
        }
    }
    private func run() {
        busy = true; problem = nil
        let plan = plan
        Task {
            defer { busy = false }
            do { try await plan.go(on: hub.client()); await hub.refresh(); dismiss() } catch { problem = error.localizedDescription }
        }
    }
}

/// Let In (opens the sheet) and Decline, for a person asking to join the hub.
struct HubAskButtons: View {
    @Environment(HubWatch.self) private var hub
    let person: PhoneKey
    @State private var letting: PhoneKey?
    @State private var busy = false

    var body: some View {
        HStack {
            Button(TiltWords.letIn) { letting = person }.buttonStyle(.borderedProminent).disabled(busy)
            Button("Decline") {
                busy = true
                Task { defer { busy = false }; try? await hub.client().decline(cid: person.cid); await hub.refresh() }
            }
            .buttonStyle(.bordered).disabled(busy)
        }
        .sheet(item: $letting) { HubLetInSheet(plan: HubLetIn(person: $0, controllers: hub.info?.c ?? [])) }
    }
}

/// What the Blinds page says to a phone that is in a Tilt Hub (HubWelcome): its blinds are coming, all here, or which
/// room is missing and why.
struct HubWelcomeCard: View {
    let welcome: HubWelcome
    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Label(TiltWords.hubName, systemImage: "point.3.connected.trianglepath.dotted").font(.headline)
            ForEach(TiltWords.welcome(welcome), id: \.self) { Text($0).font(.subheadline).foregroundStyle(.secondary) }
        }
        .frame(maxWidth: .infinity, alignment: .leading).padding(18).card()
    }
}
