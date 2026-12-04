// How Tilt words a blind's position and judges a battery, in one place for the app, the widget and the notices.
import Foundation

enum TiltWords {
    /// Within this much of level, a blind counts as open; beyond the closed line, as closed (percent of the way).
    static let openBelow = 8.0, closedAbove = 92.0
    /// Blinds within this much of each other count as "the same position" for a room's one-line summary.
    static let sameWithin = 12.0

    static func long(_ t: Double?) -> String {
        guard let t else { return "" }
        let a = abs(t)
        if a < openBelow { return "Open" }
        if a > closedAbove { return t > 0 ? "Closed, slats up" : "Closed, slats down" }
        return "\(Int(a.rounded()))% toward \(t > 0 ? "up" : "down")"
    }
    /// The Power source next to the Battery level: "Solar", "Plugged in", "Charging" (on input power, source not sure),
    /// or nil on battery. Never a named source the charging flag does not back up, or a value it does not know.
    static func powerSource(charging: Bool, src: Int?) -> String? {
        guard charging else { return nil }
        switch src {
        case 1: return "Solar"
        case 2: return "Plugged in"
        default: return "Charging"
        }
    }
    /// When a light Schedule last ran and why (SchedSlot.fwhy), `time` already formatted. nil: it has not run.
    static func lastRun(why: Int, kind: Int, time: String) -> String? {
        switch why {
        case 1: return "Last ran by light at \(time)"
        case 2: return "Last ran at \(time) (no steady reading)"
        case 3: return "Last ran at \(Schedule.onSunrise(kind) ? "sunrise" : "sunset") (no solar panel seen)"
        default: return nil
        }
    }
    /// ADR 0007: where clock and sun automations are made now, under the Schedules list.
    static let homeAutomations = "Make time, sunrise and sunset automations in Apple Home or Alexa. Schedules here follow the light, read from the controller's solar panel, and are kept on the controllers, so they run even when this phone is away. The play button runs one right now."
    /// Under an old clock or sun Schedule.
    static let oldSchedule = "Move this to Apple Home or Alexa"
    /// In a new Schedule when no covered controller offers the Light trigger yet.
    static let noLightYet = "Schedules here follow the light, read from a solar panel. They show up about a day after a panel is plugged in. For a time, sunrise or sunset, make an automation in Apple Home or Alexa."
    /// Under a Schedule that needs a location some of its controllers do not have.
    static func noPlace(_ names: [String]) -> String {
        "Will not run: no location on \(names.joined(separator: ", ")). Tap Set Location below."
    }
    /// A Schedule save refused twice: another phone changed a slot it planned to write, after a fresh read each time.
    static let schedulesChanged = "Another phone changed the schedules just now. Check the list and save again."
    /// Why a Schedule edit was not written (SchedulePlan.writes), naming the controller. `slots`: how many it has.
    static func planProblem(_ p: PlanProblem, name: (String) -> String, slots: (String) -> Int) -> String {
        switch p {
        case .full(let c): return "\(name(c)) already has \(slots(c)) schedules."
        case .notRead(let c): return "\(name(c)) did not answer. Try again when it is reachable."
        case .noLight(let c): return "\(name(c)) needs a firmware update before it can run a Schedule that follows the light."
        case .noPlace(let c): return "\(name(c)) has no location, so this Schedule would never run. Tap Set Location, then save again."
        }
    }
    /// The Starts picker's name for a Schedule kind.
    static func kindName(_ kind: Int) -> String {
        ["At a time", "At sunrise", "At sunset", "When it gets light", "When it gets dark"][max(0, min(4, kind))]
    }
    /// What a light trigger does, under the Starts picker.
    static func lightTrigger(_ kind: Int) -> String {
        let (what, when) = kind == 3 ? ("light", "sunrise") : ("dark", "sunset")
        return "Runs when the controller's solar panel sees it get \(what), within 90 minutes of \(when), once a day. With no steady reading by then, it runs at the end of that time; with no solar panel, at \(when)."
    }
    /// What a schedule or button does: "Open", "Close up", "Close down", or a position.
    static func action(_ tilt: Int) -> String {
        tilt == 0 ? "Open" : tilt == 100 ? "Close up" : tilt == -100 ? "Close down" : long(Double(tilt))
    }
    /// What the chosen role can do, under the Guest/Owner picker on the join sheet.
    static func role(owner: Bool) -> String {
        owner
            ? "An owner can also change settings, run blind setup, make schedules, and let in or remove people."
            : "A guest can open and close the blinds and make or change scenes."
    }
    /// The same on the Tilt Hub's Let In sheet (HubLetIn), where a Guest gets the rooms ticked.
    static func hubRole(owner: Bool) -> String {
        owner
            ? "An owner can use every room, change settings, run Setup, and let in or remove people."
            : "A guest can open and close the blinds in the rooms you pick, and make or change scenes."
    }
    /// The hub has no other name (firmware hub_api.h helloJson).
    static let hubName = "Tilt Hub"
    // ---- letting people in: the glossary's "let in", never "approve" (CONTEXT.md)
    static let letIn = "Let In"
    static let waitingToBeLetIn = "Waiting for an owner to let you in"
    static let howYouAreLetIn = "The owner opens Tilt and lets you in. Their phone shows the same code."
    static let noOwnerToLetIn = "If no owner can let you in (a lost or replaced phone), you can still get in by showing you are at the window."
    static let joinNoticeBody = "Open Tilt to let them in or decline."
    static let sameCode = "Their phone shows this same code. If it does not match, decline."
    static func asksToJoin(_ name: String) -> String { "\(name) asks to join" }
    static let rooms = "Rooms"
    static let changeRole = "Role and Rooms"
    /// Share Tilt: the App Store listing (no country in the path, so it opens in every region) and the message the
    /// share sheet sends with it. The only place they are written in the app; README and the site have the same link
    /// (tools/test_tools.py keeps them the same).
    static let appStoreLink = "https://apps.apple.com/app/id6837874705"
    static let shareMessage = "Tilt opens and closes our blinds from your iPhone. Get the app, then ask to join when you are here."
    /// Let Someone In, under an Owner's People list: sharing the app lets nobody in; the Owner's Let In does.
    static let letSomeoneIn = ["Share Tilt with them.", "At your home, on your Wi-Fi, they open Tilt.", "They tap Ask to Join.", "You tap \(letIn)."]
    /// A Guest cannot let anyone in: one line on how someone joins.
    static let guestJoins = "Someone new opens Tilt at home and taps Ask to Join on the Tilt Hub, then an owner lets them in."
    /// The People footers: a controller's (people join through the hub now) and the hub's.
    static func controllerPeopleFooter(owner: Bool) -> String {
        "Tap a name to change it." + (owner ? " Swipe left on someone to remove them or change their role." : " \(guestJoins)")
    }
    static func hubPeopleFooter(owner: Bool) -> String {
        owner ? "Swipe left on someone to remove them, or to change their role and rooms." : guestJoins
    }
    /// A room an owner removed this phone from (or that was reset).
    static func roomGone(_ name: String) -> String { "\(name) is no longer on this iPhone: it was reset, or an owner removed you. To use it again, add it from Add." }
    /// What the Blinds page says to a phone in a Tilt Hub (HubWelcome): one line, or one per missing room.
    static func welcome(_ w: HubWelcome) -> [String] {
        switch w {
        case .gettingBlinds: return ["Getting your blinds…"]
        case .youAreIn: return ["You're in. These are the blinds on \(hubName)."]
        case .noBlindsYet: return ["No blinds on this \(hubName) yet. Its owner adds them."]
        case .missing(let gaps):
            return gaps.map { g in
                switch g.why {
                case .asleep: return "\(g.name) is asleep. It will appear when it wakes."
                case .update: return "\(g.name) needs an update before it can be shared. Its owner updates it in Settings."
                case .full: return "\(g.name) has no room for another phone. Its owner can remove one in its People list."
                }
            }
        }
    }
    /// The developer page's note after a Port's sensor: a Port the board does not have ("there" 0, #386), or one with
    /// nothing plugged in.
    static func portNote(there: Double?, pres: Double?) -> String {
        if there == 0 { return " · not on this board" }
        return pres == 1 ? "" : " · nothing plugged in"
    }
    static func status(_ b: BlindState) -> String {
        if b.emptyPort { return "Not connected" }
        if b.cal == 0 { return "Setup required" }
        if b.mov == 1 { return "Moving to \(long(b.tgt).lowercased())" }
        if b.q == 1 { return "Waiting its turn" }
        if b.stuck { return "Did not move" }
        return long(b.tilt)
    }
    /// One line for a whole room.
    static func room(_ s: ControllerState) -> String {
        let ready = s.b.filter(\.ready)
        if ready.isEmpty { return "Needs setup" }
        if s.mv >= 0 { return "Moving" }
        let tilts = ready.compactMap(\.tilt)
        guard let first = tilts.first else { return "\(ready.count) blind\(ready.count == 1 ? "" : "s")" }
        return tilts.allSatisfy({ abs($0 - first) < sameWithin }) ? long(first) : "Mixed tilts"
    }
    /// A controller that has not answered (Unreachable), and when it was last seen. (Asleep is never shown: it is normal.)
    static func away(lastSeen: Date?, now: Date = .now) -> String {
        guard let t = lastSeen else { return "Unreachable" }
        let f = RelativeDateTimeFormatter(); f.unitsStyle = .short
        let ago = now.timeIntervalSince(t) < 60 ? "just now" : f.localizedString(for: t, relativeTo: now)
        return "Unreachable · last seen \(ago)"
    }
    /// The widget's shorter line: Open, Closed, or how far closed on average.
    static func short(_ s: ControllerState) -> String {
        let tilts = s.b.filter(\.ready).compactMap(\.tilt)
        if tilts.isEmpty { return "Needs setup" }
        if s.mv >= 0 { return "Moving" }
        let a = tilts.map { abs($0) }.reduce(0, +) / Double(tilts.count)
        return a < openBelow ? "Open" : a > closedAbove ? "Closed" : "\(Int(a.rounded()))% closed"
    }
}

/// A warning on a blind's sheet, and where to read how to fix it (nil: nothing to read).
struct BlindWarning: Equatable, Identifiable {
    let text: String
    let link: URL?
    var id: String { text }
    /// How to burn a sensor to PWM: the sensor bench tool in the firmware's README.
    static let sensorBenchTool = URL(string: "https://github.com/DrakeAnglin/tilt/blob/main/firmware/README.md#as5600_setup-sensor-bench-tool")!
    static let analogSensor = BlindWarning(text: "Sensor not set to PWM: run the sensor bench tool", link: sensorBenchTool)
    static let stuck = BlindWarning(text: "The motor ran but the sensor saw no movement. Check that the blind's rod is turning.", link: nil)
    /// The warnings on a blind's sheet, in order. A shown blind whose sensor runs on the analog fallback, which is noisy
    /// near the motor (#256); a set-up blind whose last move ran the motor but saw no turn.
    static func all(_ b: BlindState) -> [BlindWarning] {
        var out: [BlindWarning] = []
        if b.listed && b.analogSensor { out.append(analogSensor) }
        if b.ready && b.stuck { out.append(stuck) }
        return out
    }
}

/// The words of Tilt's push alerts (the Tilt Hub sends what happened; the alerts extension turns it into these).
/// kind: what happened (the hub's names, firmware/tilt_hub/main/hub_alerts.h); room: the controller's name;
/// detail: the blind's name (stall), the battery percent, or why an update failed.
enum AlertWords {
    /// A push's words from the Alert record's fields as iCloud sends them (kind, room name, detail). Nil with no kind:
    /// then iOS shows the push as it came.
    static func push(_ fields: [String: Any]?) -> (title: String, body: String)? {
        guard let f = fields, let kind = f["kind"] as? String else { return nil }
        let room = f["name"] as? String ?? "", detail = f["detail"] as? String ?? ""
        return (title(kind: kind, room: room, detail: detail), body(kind: kind, room: room, detail: detail))
    }
    static func title(kind: String, room: String, detail: String) -> String {
        switch kind {
        case "stall": return detail.isEmpty ? "\(room): a blind got stuck" : "\(room): \(detail) got stuck"
        case "silent": return "\(room) is not responding"
        case "batt-low": return "\(room): battery low"
        case "batt-crit": return "\(room): battery almost empty"
        case "batt-dead": return "\(room): battery empty"
        case "update": return "\(room): update failed"
        case "hub-update": return "Tilt Hub: update failed"
        case "hub-offline": return "Tilt Hub is offline"
        case "test": return "\(room): test alert"
        default: return "\(room) needs a look"
        }
    }
    static func body(kind: String, room: String, detail: String) -> String {
        let pct = Int(detail).map { "The battery is at \($0)%. " } ?? ""
        switch kind {
        case "stall": return "It stopped before it got where it was going. Check that nothing is in its way, then try again."
        case "silent": return "Your Tilt Hub has not heard from it for a while. Check that its battery is charged and that it is within reach of the hub."
        case "batt-low": return pct + "Plug in the charging cable soon."
        case "batt-crit": return pct + "Plug in the charging cable: the blinds will stop moving soon."
        case "batt-dead": return "The battery is too low to move the blinds. Plug in the charging cable."
        case "update": return detail.isEmpty ? "The new firmware did not go on. It still runs the old one: try again from the Tilt Hub page." : "\(detail.capitalizedFirst). It still runs the old firmware: try again from the Tilt Hub page."
        case "hub-update": return "The new firmware \(detail) did not start, so the hub went back to the one it had. Everything still works."
        case "test": return "Push alerts from your Tilt Hub work."
        case "hub-offline": return "Your iPhone is on your home Wi-Fi but can't reach the hub. Check that it is plugged in."
        default: return "Open Tilt to see what happened."
        }
    }
}

extension ControllerState.Battery {
    /// Below this, on battery, Tilt warns that the battery is low; below criticalPercent, that it is almost empty.
    /// The hub's alerts use the same lines (alert_rules.h ALERT_LOW_PCT).
    static let lowPercent = 20, criticalPercent = 10
    var charging: Bool { st != "battery" }
    /// Below the motor cut-off: the controller won't move any blind until it is charged.
    var tooLowToMove: Bool { low == 1 }
    /// Worth a warning (the rule is BatteryReading.isLow, Shared/BatteryNotice.swift).
    var isLow: Bool { reading.isLow }
}
