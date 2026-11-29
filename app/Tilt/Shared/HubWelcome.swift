// What the Blinds page says to a phone that is in a Tilt Hub, after Let In (like JoinProgress for one controller): its
// blinds are coming, they are all here (once per hub), one or more rooms are missing and why, or the hub has none.
// And the one rule for the empty "Add a New Device" card: never while this phone is in a hub, except an Owner's hub
// with no controllers yet. The words are TiltWords.welcome.
import Foundation

enum HubWelcome: Equatable {
    case gettingBlinds
    case youAreIn
    case missing([Gap])
    case noBlindsYet

    /// A room that did not come, and why.
    struct Gap: Equatable {
        let name: String
        let why: Why
        enum Why: Equatable { case asleep, update, full }
    }
    /// How long "You're in" stays after it first shows.
    static let youAreInFor: TimeInterval = 10

    /// inHub: this phone is in a hub (not waiting). listed: the controllers the hub lists for it (nil: not read yet).
    /// held: the controllers it has rooms for. gaps: what the last sync could not get. welcomedAt: when "You're in"
    /// first showed for this hub (nil: never). Nil: nothing to say.
    static func of(inHub: Bool, owner: Bool, listed: [String]?, held: Set<String>, gaps: [Gap], welcomedAt: Date?, now: Date = .now) -> HubWelcome? {
        guard inHub else { return nil }
        guard let listed else { return owner ? nil : .gettingBlinds }
        if listed.isEmpty { return owner ? nil : .noBlindsYet }      // an Owner's empty hub: the Add a New Device card
        if !gaps.isEmpty { return .missing(gaps) }
        guard listed.allSatisfy(held.contains) else { return .gettingBlinds }
        guard let at = welcomedAt else { return .youAreIn }
        return now.timeIntervalSince(at) < youAreInFor ? .youAreIn : nil
    }
    /// The empty "Add a New Device" card on the Blinds page (when this phone has no rooms): only with no hub, or for an
    /// Owner whose hub has no controllers yet. A phone just let in never lands on it.
    static func showsAddCard(inHub: Bool, owner: Bool, listed: [String]?) -> Bool { !inHub || (owner && listed?.isEmpty == true) }
}
