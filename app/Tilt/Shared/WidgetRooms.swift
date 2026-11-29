// What the Home Screen widget says (TiltWidget/TiltWidget.swift draws it): one line per room, read from each
// controller, and when to look again.
import Foundation

/// One room on the widget: its name, its one-line status and how closed it is (0 open … 1 closed).
struct RoomLine: Hashable { let name: String; let status: String; let closed: Double }

/// One moment of the widget: the rooms, and whether this iPhone has any controller at all.
struct TiltEntry {
    let date: Date
    let rooms: [RoomLine]
    let paired: Bool
    var moving: Bool { rooms.contains { $0.status == "Moving" } }
    /// Seconds until the widget looks again: soon while a blind is moving.
    var refresh: TimeInterval { moving ? 20 : 900 }
    /// The rooms there is room for: one on the small widget, two on the medium one.
    func shown(small: Bool) -> ArraySlice<RoomLine> { rooms.prefix(small ? 1 : 2) }
    /// The widget gallery's sample.
    static func placeholder(at date: Date = .now) -> TiltEntry {
        TiltEntry(date: date, rooms: [RoomLine(name: "Living Room", status: "Open", closed: 0)], paired: true)
    }
}

enum WidgetRooms {
    /// The room's line from its state: how closed is the average of its ready blinds' tilts, up or down alike.
    static func line(_ s: ControllerState) -> RoomLine {
        let tilts = s.b.filter(\.ready).compactMap(\.tilt)
        let closed = tilts.isEmpty ? 0 : tilts.map { abs($0) }.reduce(0, +) / Double(tilts.count) / 100
        return RoomLine(name: s.name, status: TiltActions.words(s), closed: closed)
    }
    /// Ask every controller for its state; one that does not answer is "Not reachable", under its saved name.
    static func load(_ links: [(ControllerRecord, ControllerClient)] = TiltActions.clients(), now: Date = .now) async -> TiltEntry {
        var rooms: [RoomLine] = []
        for (rec, client) in links {
            if let s = try? await client.state() { rooms.append(line(s)) } else { rooms.append(RoomLine(name: rec.name, status: "Not reachable", closed: 0)) }
        }
        return TiltEntry(date: now, rooms: rooms, paired: !links.isEmpty)
    }
}
