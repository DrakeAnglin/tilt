// Pull to refresh: one refresh for every page (AppModel.refresh in Tilt/Model.swift). Every part runs at the same
// time; the spinner stops when all are done or the limit passes. A part still running is left alone, not canceled:
// its answer still lands, just after the spinner.
import Foundation

enum Refresh {
    /// One ask through the Tilt Hub fits (the hub waits 2.5 s for a controller), and it is still short.
    static let limit = Duration.seconds(4)

    @MainActor static func all(limit: Duration = Refresh.limit, parts: [@MainActor () async -> Void]) async {
        guard !parts.isEmpty else { return }
        let join = Join(left: parts.count)
        await withCheckedContinuation { (c: CheckedContinuation<Void, Never>) in
            join.done = c
            for p in parts { Task { await p(); join.finished() } }
            join.timer = Task { try? await Task.sleep(for: limit); join.release() }
        }
    }

    @MainActor private final class Join {
        var left: Int
        var done: CheckedContinuation<Void, Never>?
        var timer: Task<Void, Never>?
        init(left: Int) { self.left = left }
        func finished() { left -= 1; if left == 0 { release() } }
        func release() { timer?.cancel(); done?.resume(); done = nil }
    }
}
