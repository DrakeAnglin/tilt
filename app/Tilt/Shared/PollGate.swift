// The wait between two asks of one poll loop (a controller's, Controller.start in Tilt/Model.swift). Pull to refresh
// ends that wait early and holds the spinner until the ask it started is answered or missed. It never adds an ask of
// its own: a pull only moves the loop's next ask forward, so it costs a controller nothing the open app does not.
import Foundation

@MainActor
final class PollGate {
    /// Where the loop is. `idle`: no loop. `asking`: an ask is out. `answered`: its answer is in, the wait not begun.
    private enum Phase { case idle, asking, answered, sleeping }
    private var phase = Phase.idle
    private var sleeper: Task<Void, Never>?
    private var pulled = false                                        // a pull came after the answer, before the wait
    private var waiters: [Int: CheckedContinuation<Void, Never>] = [:]
    private var nextWaiter = 0

    /// The loop starts (its first ask is under way) and stops.
    func begin() { phase = .asking }
    func end() { phase = .idle; sleeper?.cancel(); releaseAll() }
    /// The loop's sleep: the full gap, or less when a pull comes.
    func wait(_ gap: Duration) async {
        defer { phase = .asking; sleeper = nil }
        if pulled { pulled = false; return }
        phase = .sleeping
        let s = Task { _ = try? await Task.sleep(for: gap) }
        sleeper = s
        await withTaskCancellationHandler { await s.value } onCancel: { s.cancel() }
    }
    /// The loop has its answer, or its miss.
    func answered() { phase = .answered; releaseAll() }
    /// A pull: ask now, and return when that answer or miss is in, or after `limit`. Calls at the same moment share one ask.
    func now(limit: Duration) async {
        switch phase {
        case .idle: return
        case .sleeping: sleeper?.cancel()
        case .answered: pulled = true
        case .asking: break                                           // the ask under way is fresh: wait for it
        }
        let id = nextWaiter; nextWaiter += 1
        let timer = Task { [weak self] in
            try? await Task.sleep(for: limit)
            if !Task.isCancelled { self?.release(id) }
        }
        await withCheckedContinuation { waiters[id] = $0 }
        timer.cancel()
    }

    private func release(_ id: Int) { waiters.removeValue(forKey: id)?.resume() }
    private func releaseAll() { let w = waiters; waiters = [:]; w.values.forEach { $0.resume() } }
}
