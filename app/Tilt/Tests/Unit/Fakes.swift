// What the store and screen tests share: a fresh demo room as a controller that notes every command, a fake Tilt
// Hub, and a way to lay a screen out in a window (so its body runs, as on a phone).
import CryptoKit
import SwiftUI
import XCTest
@testable import Tilt

/// A controller transport that notes each command, answers from `inner` (a fresh demo room unless told otherwise),
/// and can refuse a command or answer it with other JSON, by its path.
actor Recorder: ControllerTransport {
    nonisolated let host: String
    private let inner: any ControllerTransport
    private(set) var sent: [String] = []
    private var refused: [String: String] = [:]
    private var answers: [String: [String]] = [:]
    init(host: String = "10.0.0.9", inner: any ControllerTransport = Demo()) { self.host = host; self.inner = inner }

    func move(to host: String) {}
    func call(_ command: String) async throws -> Data {
        sent.append(command)
        let path = String(command.split(separator: "?").first ?? "")
        if let why = refused[path] { throw TiltError(why) }
        if var list = answers[path], !list.isEmpty {
            let a = list.removeFirst()
            answers[path] = list.isEmpty ? nil : list
            return Data(a.utf8)
        }
        return try await inner.call(command)
    }
    /// The command at `path` throws `why` from now on.
    func refuse(_ path: String, _ why: String = "No.") { refused[path] = why }
    func allow(_ path: String) { refused[path] = nil }
    /// The next calls of `path` get these answers, one each, then `inner` answers again.
    func answer(_ path: String, _ json: String...) { answers[path, default: []] += json }
    /// The commands sent at `path`.
    func sent(_ path: String) -> [String] { sent.filter { $0 == path || $0.hasPrefix(path + "?") } }
}

@MainActor
enum Fixture {
    /// A controller on this phone, reached through `transport`, with its state read once.
    static func controller(_ transport: Recorder = Recorder(), id: String = "c1", name: String = "Room", owner: Bool = true,
                           host: String = "10.0.0.9", read: Bool = true) async -> Controller {
        let rec = ControllerRecord(id: id, name: name, host: host, cid: "0000000000000001", owner: owner)
        let c = Controller(record: rec, client: ControllerClient(transport: transport))
        if read { c.state = try? await c.client.state() }
        return c
    }
    static func person(_ cid: String, _ name: String, owner: Bool = false, me: Bool = false, wait: Bool = false, code: String? = nil) -> PhoneKey {
        PhoneKey(cid: cid, name: name, owner: owner ? 1 : 0, me: me ? 1 : 0, wait: wait ? 1 : 0, code: code)
    }
    static func release(_ version: String, file: String = "fw.bin", sha: String = "", notes: String? = nil) -> FirmwareRelease {
        var j: [String: Any] = ["version": version, "file": file, "size": 3, "sha256": sha]
        if let notes { j["notes"] = notes }
        return try! JSONDecoder().decode(FirmwareRelease.self, from: JSONSerialization.data(withJSONObject: j))
    }
    static func decode<T: Decodable>(_ type: T.Type, _ json: String) -> T { try! JSONDecoder().decode(T.self, from: Data(json.utf8)) }

    /// Lay `view` out in a window `width` wide and `height` tall, so SwiftUI runs its body (and the rows a list shows), let its
    /// tasks run for `settle` seconds, then take it down again.
    static func render(_ view: some View, width: CGFloat = 400, height: CGFloat = 2600, settle: TimeInterval = 0.5) async {
        let (window, host) = show(view, width: width, height: height)
        try? await Task.sleep(for: .seconds(settle))
        host.view.layoutIfNeeded()
        try? await Task.sleep(for: .milliseconds(100))
        window.isHidden = true
        window.rootViewController = nil
    }
    /// The same, at once: the screen's tasks (`.task`, `.onAppear` work) do not get to run.
    static func renderNow(_ view: some View, height: CGFloat = 2600) {
        let (window, host) = show(view, width: 400, height: height)
        RunLoop.main.run(until: Date().addingTimeInterval(0.3))
        host.view.layoutIfNeeded()
        window.isHidden = true
        window.rootViewController = nil
    }
    private static func show(_ view: some View, width: CGFloat, height: CGFloat) -> (UIWindow, UIViewController) {
        let host = UIHostingController(rootView: view)
        let scene = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.first!
        let window = UIWindow(windowScene: scene)
        window.frame = CGRect(x: 0, y: 0, width: width, height: height)
        window.rootViewController = host
        window.isHidden = false
        host.view.setNeedsLayout(); host.view.layoutIfNeeded()
        return (window, host)
    }
}

/// A Tilt Hub for Bluetooth setup: owner or not, and its client (a fresh demo hub unless told otherwise).
@MainActor
final class FakeHub: SetupHub {
    var isOwner: Bool
    var record: HubRecord?
    var host: String?
    var transport: any ControllerTransport
    private(set) var started = 0, refreshed = 0, added = 0
    init(owner: Bool, connected: Bool = true, transport: any ControllerTransport = DemoHub()) {
        isOwner = owner
        record = connected ? HubRecord(id: "hub", host: "10.0.0.2", cid: "00000000000000aa", owner: owner) : nil
        host = connected ? "10.0.0.2" : nil
        self.transport = transport
    }
    func client() throws -> HubClient {
        guard record != nil else { throw TiltError("This iPhone is not connected to the Tilt Hub.") }
        return HubClient(transport: transport)
    }
    func start() { started += 1 }
    func refresh() async { refreshed += 1 }
    func justAdded() { added += 1 }
}

/// Wait (on the main actor) until `done` holds, or fail after `seconds`.
@MainActor
func eventually(_ what: String, seconds: TimeInterval = 5, file: StaticString = #filePath, line: UInt = #line, _ done: () async -> Bool) async {
    let end = Date().addingTimeInterval(seconds)
    while Date() < end {
        if await done() { return }
        try? await Task.sleep(for: .milliseconds(20))
    }
    XCTFail("timed out: \(what)", file: file, line: line)
}
