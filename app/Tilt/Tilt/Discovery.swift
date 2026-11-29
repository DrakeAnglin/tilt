// Finding controllers: the Tilt Hub announces each of its controllers with Bonjour as _tilt._tcp, with its id, the
// address to reach it at ("<hub>/c/<id>") and whether it already has an owner.
import Foundation
import Network
import Observation

struct FoundController: Identifiable, Equatable {
    let id: String, name: String, host: String
    let owned: Bool
}

@MainActor @Observable
final class Discovery {
    var found: [FoundController] = []
    /// Bonjour's browser while it runs (the tests hand it results).
    private(set) var browser: NWBrowser?
    /// Starts the browser looking: on the Wi-Fi in the app; a test does not start it and hands it results itself.
    @ObservationIgnored var startBrowser: (NWBrowser) -> Void = { $0.start(queue: .main) }

    func start() {
        guard browser == nil else { return }
        let b = NWBrowser(for: .bonjourWithTXTRecord(type: "_tilt._tcp", domain: nil), using: .tcp)
        b.browseResultsChangedHandler = { [weak self] results, _ in
            let list = Discovery.found(results.compactMap { if case let .bonjour(txt) = $0.metadata { txt } else { nil } })
            Task { @MainActor in self?.found = list }
        }
        startBrowser(b)
        browser = b
    }
    func stop() { browser?.cancel(); browser = nil }

    /// The controllers in what Bonjour found (each announcement's TXT record), by name.
    nonisolated static func found(_ announcements: [NWTXTRecord]) -> [FoundController] {
        var list: [FoundController] = []
        var viaHub: Set<String> = []
        for txt in announcements {
            guard let id = txt["id"], let ip = txt["ip"], !ip.isEmpty, ip != "0.0.0.0" else { continue }
            let f = FoundController(id: id, name: txt["name"] ?? "Blinds", host: ip, owned: txt["owned"] == "1")
            // Older controllers announced themselves on Wi-Fi; such an announcement can linger in the phone's
            // cache. The hub's one wins.
            if txt["via"] == "hub" { list.removeAll { $0.id == id }; viaHub.insert(id); list.append(f) }
            else if !viaHub.contains(id) && !list.contains(where: { $0.id == id }) { list.append(f) }
        }
        return list.sorted { $0.name < $1.name }
    }
}
