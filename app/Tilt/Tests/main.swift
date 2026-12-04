// Tests for the parts of Tilt that must agree with the controller's firmware: the version check, the codes and proofs
// derived from a key, the sealed-command format, and the demo room's answers. Run with tools/app_tests.sh.
// Reference values come from the firmware's own formulas (sec.h, web.h), computed in Python.
import CryptoKit
import Foundation
import Matter

var failures = 0, passed = 0
func check(_ ok: Bool, _ what: String, file: String = #file, line: Int = #line) {
    if ok { passed += 1 } else { failures += 1; print("FAIL line \(line): \(what)") }
}

// ---- firmware versions
check(Api.tooOld("2.2.0-dev8"), "dev8 is older than the app needs")
check(!Api.tooOld(Api.minFirmware), "the minimum itself is fine")
check(!Api.tooOld("2.2.0-dev11"), "dev11 is newer than dev9")
check(!Api.tooOld("2.2.0"), "a release is newer than its dev builds")
check(Api.tooOld("2.1.9"), "2.1.9 is older")
check(!Api.tooOld("3.0.0-dev1"), "3.0 dev is newer")
check(Api.version("2.2.0-dev10").lexicographicallyPrecedes(Api.version("2.2.0-dev11")), "dev10 before dev11 (not as text)")

// ---- values derived from a pairing key must match the firmware
let key = SymmetricKey(data: Data(0..<32))
let paired = Paired(cid: Data(repeating: 1, count: 8), key: key, owner: false, waiting: true)
check(paired.code == "1585", "the 4-digit join code matches the firmware's askCode (got \(paired.code))")
check(Data(HMAC<SHA256>.authenticationCode(for: Data("removed".utf8), using: key)).prefix(16).hex == "4dfa3acdc02eec5dcd9abb405f387e13", "the removal proof matches the firmware")
check(Data(HMAC<SHA256>.authenticationCode(for: Data("confirm".utf8), using: key)).prefix(8).hex == "ae667c53b3e30bd2", "the pairing check matches the firmware")

// ---- hex as the firmware reads it (tilt_hex.h unhex, #349): lower case only, so an id has one spelling
check(Data(hex: "0123456789abcdef") == Data([0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef]), "lower-case hex reads")
check(Data(hex: "0123456789abcdef")?.hex == "0123456789abcdef", "and .hex gives the same text back")
check(Data(hex: "") == Data(), "no digits: no bytes")
for bad in ["0123456789ABCDEF", "0123456789abcdeF", "+f", "-0", " 0", "0 ", "0g", "012"] {
    check(Data(hex: bad) == nil, "\"\(bad)\" is not read")
}

// ---- the secured message format, byte for byte against the firmware's way (reference made in Python with
// tools/blinds_client.py's seal / open_reply, which mirror sec.h)
let fkey = SymmetricKey(data: Data(0..<32)), fcid = Data(hex: "0102030405060708")!, fboot = Data(hex: "a1b2c3d4")!
let (fpkt, fnonce) = try Frame.seal("/api/go?b=0&t=50", key: fkey, cid: fcid, boot: fboot, counter: 1795319000123)
check(fpkt.hex == "0102030405060708a1b2c3d4000001a20159ec3b391748e3cd237a453de6fee48b5584e189703cda3269ec699a6a459b137d5402", "a sealed command matches the firmware's format byte for byte")
check(fnonce.hex == "a1b2c3d4000001a20159ec3b", "nonce = boot id + big-endian counter")
let freply = Data(hex: "0f0e0d0c0b0a090807060504df12de3779ed9ed30c4b2482c14b48f05e05612769ee60b3")!
check((try? Frame.open(freply, key: fkey, cid: fcid, nonce: fnonce)).map { String(decoding: $0, as: UTF8.self) } == "{\"ok\":1}", "a controller reply opens")
var tampered = freply; tampered[20] ^= 1
check((try? Frame.open(tampered, key: fkey, cid: fcid, nonce: fnonce)) == nil, "a changed reply is refused")
check((try? Frame.open(freply, key: fkey, cid: fcid, nonce: Data(hex: "a1b2c3d4000001a20159ec3c")!)) == nil, "a reply to another command is refused")

// ---- first-launch name sheet: never forced (App Review 5.1.1, issue #126)
check(asksForName(saved: nil, skipped: false), "no name yet: ask once")
check(!asksForName(saved: nil, skipped: true), "Not Now tapped: never ask again, even with no name")
check(!asksForName(saved: "Sam", skipped: false), "a name is saved: no sheet")

// ---- wording and battery rules (Shared/Words.swift: one place for the app, the widget and the notices)
check(TiltWords.long(5) == "Open" && TiltWords.long(-7.9) == "Open", "within 8% of level is open")
check(TiltWords.long(93) == "Closed, slats up" && TiltWords.long(-100) == "Closed, slats down", "past 92% is closed")
check(TiltWords.long(50) == "50% toward up", "in between")
check(TiltWords.action(0) == "Open" && TiltWords.action(100) == "Close up" && TiltWords.action(-100) == "Close down", "schedule actions")
let guestLine = TiltWords.role(owner: false)
check(guestLine.contains("scenes") && guestLine.contains("open and close") && !guestLine.contains("Nothing else"), "join sheet: a guest can move the blinds and make scenes")
check(!["settings", "setup", "schedules", "people"].contains { guestLine.contains($0) }, "join sheet: the guest line promises no owner right")
check(TiltWords.role(owner: true) == "An owner can also change settings, run blind setup, make schedules, and let in or remove people.", "join sheet: the owner line, in the glossary's words (let in)")
let low = ControllerState.Battery(v: 3.6, pct: 15, st: "battery", low: 0), ok = ControllerState.Battery(v: 3.9, pct: 70, st: "battery", low: 0)
let chargingLow = ControllerState.Battery(v: 3.6, pct: 15, st: "charging", low: 0), empty = ControllerState.Battery(v: 3.3, pct: 2, st: "charging", low: 1)
check(low.isLow && !ok.isLow, "under 20% on battery is low")

// ---- Power source (Shared/Words.swift): a named source only when the charging flag backs it up and the controller is sure
check([nil, 0, 1, 2, 3].allSatisfy { TiltWords.powerSource(charging: false, src: $0) == nil }, "not charging: nothing, whatever src says")
check(TiltWords.powerSource(charging: true, src: 1) == "Solar" && TiltWords.powerSource(charging: true, src: 2) == "Plugged in", "solar and USB")
check(TiltWords.powerSource(charging: true, src: 3) == "Charging" && TiltWords.powerSource(charging: true, src: nil) == "Charging", "unknown, or an older controller or hub: Charging")
check(TiltWords.powerSource(charging: true, src: 0) == "Charging" && TiltWords.powerSource(charging: true, src: 7) == "Charging", "a value it cannot back up: Charging")
let battSrc = #"{"v":4.1,"pct":93,"st":"charging","vin":4.6,"low":0,"src":2}"#, battOld = #"{"v":4.1,"pct":93,"st":"charging","vin":4.6,"low":0}"#
check((try? JSONDecoder().decode(ControllerState.Battery.self, from: Data(battSrc.utf8)))?.src == 2, "/api/s batt with src")
let oldBatt = try? JSONDecoder().decode(ControllerState.Battery.self, from: Data(battOld.utf8))
check(oldBatt != nil && oldBatt?.src == nil, "/api/s batt from an older controller: no src")
check(!chargingLow.isLow, "charging is not low")
check(empty.isLow && empty.tooLowToMove, "too low to move is low even while charging")

// ---- battery notices (Shared/BatteryNotice.swift): one rule for the controller's own reading and the hub's
for b in [low, ok, chargingLow, empty, ControllerState.Battery(v: 4.2, pct: 100, st: "full", low: 0)] {
    let hub = BatteryReading.fromHub(pct: b.pct, low: b.low, chg: b.charging ? 1 : 0)
    check(hub == b.reading && hub?.isLow == b.isLow, "the hub's report and the controller's own reading agree (\(b.pct)% \(b.st))")
}
check(BatteryReading.fromHub(pct: 15, low: 0, chg: 1)?.isLow == false, "charging on a hub is never low")
check(BatteryReading.fromHub(pct: 15, low: 0, chg: nil)?.isLow == true, "an older hub that does not say: low, as before")
check(BatteryReading.fromHub(pct: 19, low: 0, chg: 0)?.isLow == true && BatteryReading.fromHub(pct: 20, low: 0, chg: 0)?.isLow == false, "the hub path uses lowPercent (20)")
check(BatteryReading.fromHub(pct: -1, low: 0, chg: 0) == nil, "no reading yet from the hub: nothing to judge")
let t0 = Date(timeIntervalSince1970: 1_800_000_000)
check(BatteryNotice.decide(low.reading, lastSent: nil, now: t0) == .low(pct: 15), "low and never sent: send")
check(BatteryNotice.decide(chargingLow.reading, lastSent: nil, now: t0) == nil, "charging: no notice")
check(BatteryNotice.decide(empty.reading, lastSent: nil, now: t0) == nil, "too low to move but on the cable: no notice (it is charging)")
check(BatteryNotice.decide(BatteryReading(pct: 2, charging: false, tooLowToMove: true), lastSent: nil, now: t0) == .tooLowToMove, "too low to move on battery: send")
check(BatteryNotice.decide(low.reading, lastSent: t0, now: t0.addingTimeInterval(86400)) == nil, "within a day of the last one: wait")
check(BatteryNotice.decide(low.reading, lastSent: t0, now: t0.addingTimeInterval(86401)) != nil, "a day later: again")
check(BatteryNotice.low(pct: 15).title(name: "Den") == "Den: battery low" && BatteryNotice.low(pct: 15).body.contains("15%"), "the notice wording")
final class FakeNotifier: Notifier {
    var sent: [(key: String, title: String, at: Date)] = []
    func lastSent(_ key: String) -> Date? { sent.last { $0.key == key }?.at }
    func send(_ key: String, title: String, body: String, at: Date) { sent.append((key, title, at)) }
}
let fn = FakeNotifier()
BatteryNotices.check(id: "aa", name: "Den", reading: low.reading, via: fn, now: t0)
BatteryNotices.check(id: "aa", name: "Den", reading: BatteryReading.fromHub(pct: 12, low: 0, chg: 0)!, via: fn, now: t0.addingTimeInterval(3600))
BatteryNotices.check(id: "bb", name: "Office", reading: low.reading, via: fn, now: t0.addingTimeInterval(3600))
check(fn.sent.map(\.key) == ["lowbatt.aa", "lowbatt.bb"], "once a day per controller, whichever path the reading came by")

// ---- asleep / not reachable wording
let seenAt = Date(timeIntervalSince1970: 1_800_000_000)
check(TiltWords.away(lastSeen: seenAt.addingTimeInterval(-30), now: seenAt) == "Unreachable · last seen just now", "unreachable, seen moments ago")
check(TiltWords.away(lastSeen: nil) == "Unreachable", "never seen")
check(TiltWords.away(lastSeen: seenAt.addingTimeInterval(-7200), now: seenAt).hasPrefix("Unreachable · last seen 2"), "unreachable, with when it was last seen")

// ---- command strings
check(Api.go(blind: 1, tilt: -100) == "/api/go?b=1&t=-100", "one blind")
check(Api.goAll(to: "close", gently: 10) == "/api/go?b=all&to=close&ramp=10", "a gentle move for all")
check(Api.goAll(to: "open") == "/api/go?b=all&to=open", "no ramp when not gentle")
check(Api.set("name", "Den & Hall") == "/api/set?k=name&v=Den%20%26%20Hall", "values are escaped")

// ---- the demo room answers like a controller
let demo = ControllerClient(transport: Demo.shared)
let s = try await demo.state()
check(s.b.count == 3 && s.b.allSatisfy(\.ready), "the demo has three ready blinds")
try await demo.goAll(to: "close")
let moving = try await demo.state()
check(moving.mv >= 0, "after Close the demo blinds are moving")
try await Task.sleep(for: .seconds(3.5))
let done = try await demo.state()
check(done.mv == -1 && done.b.allSatisfy { ($0.tilt ?? 0) == 100 }, "after a few seconds they are closed (slats up)")
check((try? await demo.homeSetupCode()) == nil, "Apple Home says it is not available in the demo")
// The event log answers under "lines", like the controller (firmware web.h) and ControllerClient.log()
check(await !demo.log().isEmpty, "the demo room's event log is not empty")

// ---- the client against a fake controller: no network, no crypto
actor FakeController: ControllerTransport {
    var sent: [String] = []
    var host: String { "fake" }
    func move(to host: String) {}
    func call(_ command: String) async throws -> Data {
        sent.append(command)
        if command.hasPrefix("/api/keys") { return Data(#"{"keys":[{"cid":"aa","name":"Alex","owner":1,"me":1,"wait":0,"code":""},{"cid":"bb","name":"Sam","owner":0,"me":0,"wait":1,"code":"1234"}]}"#.utf8) }
        if command.hasPrefix("/api/revoke") { return Data(#"{"ok":1,"proof":"abc"}"#.utf8) }
        if command.hasPrefix("/api/set") { return Data(#"{"ok":0,"err":"only the owner can do that"}"#.utf8) }
        return Data(#"{"ok":1}"#.utf8)
    }
}
let fake = FakeController(), fc = ControllerClient(transport: fake)
let ppl = try await fc.people()
check(ppl.count == 2 && ppl[1].wait == 1 && ppl[1].code == "1234", "people are decoded")
check((try await fc.revoke(cid: "bb")) == "abc", "remove returns the proof")
do { try await fc.setName("Den"); check(false, "a refusal throws") } catch { check(error.localizedDescription == "Only the owner can do that", "the controller's reason is passed on") }
try await fc.go(blind: 2, tilt: -40)
check(await fake.sent.last == "/api/go?b=2&t=-40", "the client builds the command")

// ---- typed settings: the names firmware web.h hSet knows
func sentBy(_ what: (ControllerClient) async throws -> Void) async -> String? { try? await what(fc); return await fake.sent.last }
check(await sentBy { try await $0.setName("Den") } == "/api/set?k=name&v=Den", "name")
check(await sentBy { try await $0.setCloseUp(false) } == "/api/set?k=closeUp&v=0", "close up")
check(await sentBy { try await $0.setFollow(true) } == "/api/set?k=sync&v=1", "follow each other")
check(await sentBy { try await $0.setSameTime(false) } == "/api/set?k=par&v=0", "same time")
check(await sentBy { try await $0.setHomeSeparate(true) } == "/api/set?k=hksep&v=1", "Home separate")
check(await sentBy { try await $0.setLocation(latitude: 41.88, longitude: -87.63) } == "/api/set?k=loc&v=41%2E880%2C%2D87%2E630", "location")
check(await sentBy { try await $0.setTimeZone("CST6CDT,M3.2.0,M11.1.0", name: "America/Chicago") } == "/api/set?k=tz&v=CST6CDT%2CM3%2E2%2E0%2CM11%2E1%2E0&n=America%2FChicago", "time zone")
check(await sentBy { try await $0.setTuning(.stall, 900) } == "/api/set?k=tune.stall&v=900", "stall tuning")
check(await sentBy { try await $0.setBlindName(blind: 1, "Left") } == "/api/set?k=b1.name&v=Left", "a blind's name")
check(await sentBy { try await $0.setBlindName(blind: 1, "Mom\u{2019}s") } == "/api/set?k=b1.name&v=Mom%E2%80%99s", "a blind's name with a curly apostrophe")
check(await sentBy { try await $0.setHidden(blind: 2, true) } == "/api/set?k=b2.hid&v=1", "hide a blind")
check(await sentBy { try await $0.setSpeed(blind: 0, 80) } == "/api/set?k=b0.speed&v=80", "a blind's speed")
check(await sentBy { try await $0.setFavorite(blind: 1, -50) } == "/api/set?k=b1.fav&v=%2D50", "a blind's favorite")
check(await sentBy { try await $0.setMotorSign(blind: 0, -1) } == "/api/set?k=b0.sign&v=%2D1", "a motor's direction")

// ---- the shared wire fixture (firmware/blinds_matter/test/wire/, made from known firmware state and checked by the
// firmware's own tests too): the app reads the same /api/cfg and writes the same slot command
let wireDir = URL(fileURLWithPath: CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "../../firmware/blinds_matter/test/wire")
let cfgData = try Data(contentsOf: wireDir.appendingPathComponent("cfg.json"))
let wcfg = try JSONDecoder().decode(ControllerConfig.self, from: cfgData)
let wsched = try JSONDecoder().decode(SchedConfig.self, from: cfgData)
check(wcfg.limits == ControllerLimits(ports: 3, slots: 8) && wsched.limits == wcfg.limits, "the limits are read from /api/cfg")
check(wcfg.there == 7 && wsched.there == 7 && wcfg.limits.there == 7 && (0..<3).allSatisfy(wcfg.limits.portThere), "the Ports there (7: all three) are read from /api/cfg")
let onePort = ControllerLimits.reported(ports: 3, slots: 8, there: 1)
check(onePort.portThere(0) && !onePort.portThere(1) && !onePort.portThere(2) && !onePort.portThere(3) && !onePort.portThere(-1), "there 1: Port 1 only")
check(ControllerLimits.reported(ports: 3, slots: 8, there: 0).there == 7 && ControllerLimits.reported(ports: 3, slots: 8, there: 9).there == 1,
      "there 0 is a fault, read as every Port; bits above the Ports are cut (wire.h thereOfWire)")
check(wcfg.b[0].name == "Mom\u{2019}s caf\u{E9}", "a blind name as typed, from /api/cfg")
check(wcfg.name == "Den \"East\"" && wcfg.b.count == wcfg.limits.ports && wcfg.b[2].hid == 1 && wcfg.b[1].fav == -50 && wcfg.par == 0 && wcfg.tzn == "America/Chicago", "the config decodes")
check(wsched.sched.count == wsched.limits.slots && wsched.sched[2].gid == 4_000_000_000 && wsched.sched[2].off == -15 && wsched.lat == 41.88, "the Schedule slots decode")
let slotWrite = try String(contentsOf: wireDir.appendingPathComponent("slot_write.txt"), encoding: .utf8).trimmingCharacters(in: .whitespacesAndNewlines)
check(ControllerClient.scheduleCommand(slot: 2, wsched.sched[2], held: .empty) == slotWrite, "writing slot 2's Schedule into it, seen empty, is the fixture's command")
try await fc.setSchedule(slot: 2, wsched.sched[2], held: .empty)
check(await fake.sent.last == slotWrite, "the client sends that command")
// the controller's refusal when the slot holds another Schedule now (#372): its own error, so the store can read again
struct Answering: ControllerTransport {
    let answer: Data
    var host: String { "answering" }
    func move(to host: String) async {}
    func call(_ command: String) async throws -> Data { answer }
}
let refusedAnswer = try Data(contentsOf: wireDir.appendingPathComponent("slot_refused.json"))
do { try await ControllerClient(transport: Answering(answer: refusedAnswer)).setSchedule(slot: 2, wsched.sched[2], held: .empty); check(false, "a refused slot write throws") }
catch { check(error is ScheduleChanged, "the answer in slot_refused.json throws ScheduleChanged (got \(error))") }
do { try await ControllerClient(transport: Answering(answer: Data(#"{"ok":0,"err":"no such schedule"}"#.utf8))).setSchedule(slot: 9, wsched.sched[2], held: .empty); check(false, "another refusal throws") }
catch { check(!(error is ScheduleChanged) && error.localizedDescription == "No such schedule", "any other refusal is a TiltError, as before (got \(error))") }
let oldCfg = Data(#"{"name":"Den","closeUp":1,"sync":0,"tzn":"","b":[],"sched":[]}"#.utf8)
check((try? JSONDecoder().decode(ControllerConfig.self, from: oldCfg))?.limits == .fallback && (try? JSONDecoder().decode(SchedConfig.self, from: oldCfg))?.limits == .fallback,
      "older firmware without limits: 3 Ports and 8 slots")
check((try? JSONDecoder().decode(ControllerConfig.self, from: oldCfg))?.limits.there == 7, "older firmware without there: every Port is there")
check(Schedule.everyPort([("den", ControllerLimits(ports: 2, slots: 8)), ("hall", .fallback)]).count == 5, "every Port follows each controller's limits")
check(Schedule.everyPort([("den", onePort), ("hall", .fallback)]) == Set([BlindTarget(controller: "den", blind: 0)] + (0..<3).map { BlindTarget(controller: "hall", blind: $0) }),
      "every Port: only the Ports a board has")
// the Light trigger on the wire: a panel seen, and when a light slot last ran and why
check(wsched.panelSeen && wsched.sched[2].kind == 4 && wsched.sched[2].fat == 1_795_385_700 && wsched.sched[2].fwhy == 1, "the fixture's panel and last fire decode")
check(wsched.sched[0].fat == 0 && wsched.sched[0].fwhy == 0, "a slot that never fired: 0 and 0")
check((try? JSONDecoder().decode(SchedConfig.self, from: oldCfg)).map { !$0.panelSeen } == true, "older firmware (no panel field): no panel seen")
let oldSlot = Data(#"{"on":1,"days":127,"mask":1,"min":0,"tilt":0,"kind":2,"off":0,"ramp":0,"gid":5}"#.utf8)
check((try? JSONDecoder().decode(SchedSlot.self, from: oldSlot)).map { $0.fat == nil && $0.fwhy == nil } == true, "older firmware's slot (no fat, fwhy) decodes")
let fromFixture = SchedulePlan.schedules([("den", wsched.sched)]).first { $0.id == 4_000_000_000 }
check(fromFixture?.kind == 4 && fromFixture?.lastRun["den"] == LastRun(at: Date(timeIntervalSince1970: 1_795_385_700), why: 1), "a Schedule carries each controller's last run")

// /api/s blinds (wire/state_blinds.json): a sensor never burned to PWM shows the warning, nothing else does (#256)
let stBlinds = try JSONDecoder().decode([BlindState].self, from: Data(contentsOf: wireDir.appendingPathComponent("state_blinds.json")))
check(stBlinds.count == 5 && stBlinds.map(\.analogSensor) == [false, true, false, false, false], "the sensor signal decodes: only Left is analog")
check(stBlinds.map(BlindWarning.all) == [[], [.analogSensor], [], [], []], "the sensor warning only on the analog blind")
// a Port the board does not have ("there":0, #386): not listed, and not an empty Port either
check(stBlinds[4].there == 0 && !stBlinds[4].portThere && !stBlinds[4].listed && !stBlinds[4].emptyPort, "a Port not on the board: not listed, not an empty Port")
check(stBlinds[..<4].allSatisfy { $0.there == nil && $0.portThere } && stBlinds[..<4].map(\.listed) == [true, true, false, false] && stBlinds[..<4].map(\.emptyPort) == [false, false, true, false],
      "the other entries as before: Port 3 is an empty Port, Right is hidden")
check(BlindWarning.analogSensor.text == "Sensor not set to PWM: run the sensor bench tool", "the warning's words")
check(TiltWords.portNote(there: 0, pres: 0) == " · not on this board" && TiltWords.portNote(there: 1, pres: 0) == " · nothing plugged in" &&
      TiltWords.portNote(there: nil, pres: 1) == "", "the developer page: a Port not on the board, an empty one, one in use")
check(TiltWords.status(stBlinds[2]) == "Not connected", "an empty Port: not connected")
let hiddenAnalog = try JSONDecoder().decode(BlindState.self, from: Data(#"{"name":"R","hid":1,"pres":1,"seen":1,"cal":1,"tilt":0,"tgt":null,"mov":0,"q":0,"fav":0,"ang":3,"last":"","an":1}"#.utf8))
check(hiddenAnalog.analogSensor && BlindWarning.all(hiddenAnalog).isEmpty, "a hidden blind is not shown, so no warning")
let stuckAnalog = try JSONDecoder().decode(BlindState.self, from: Data(#"{"name":"L","hid":0,"pres":1,"seen":1,"cal":1,"tilt":0,"tgt":null,"mov":0,"q":0,"fav":0,"ang":3,"last":"blocked","an":1}"#.utf8))
check(BlindWarning.all(stuckAnalog) == [.analogSensor, .stuck] && BlindWarning.stuck.link == nil, "a stuck blind on an analog sensor: both warnings, the sensor first")
check(Set(BlindWarning.all(stuckAnalog).map(\.id)).count == 2, "the two warnings have their own ids (the sheet lists them by id)")
check(BlindWarning.all(stBlinds[0]).isEmpty && !stBlinds[3].ready, "a blind that moved fine: no warning")
let benchLink = BlindWarning.all(stBlinds[1]).first?.link
check(benchLink?.fragment == "as5600_setup-sensor-bench-tool" && benchLink?.path.hasSuffix("firmware/README.md") == true, "the warning links to the sensor bench tool")

// ---- the hub link's vectors (firmware/blinds_matter/test/wire/link.json, made by tools/link_vectors.py and checked by
// the firmware's link_test.cpp): this app seals, opens and derives keys the same way
let lv = try JSONDecoder().decode([String: String].self, from: Data(contentsOf: wireDir.appendingPathComponent("link.json")))
func lvData(_ k: String) -> Data { Data(hex: lv[k] ?? "") ?? Data() }
// The app's own derivation (Secure.pairingKey, what Secure.pair uses), not a copy of its formula
let lvKey = Secure.pairingKey(shared: lvData("shared"), phone: lvData("cpub"), controller: lvData("dpub"), salt: Data()).key
let lvSaltedKeys = Secure.pairingKey(shared: lvData("shared"), phone: lvData("cpub"), controller: lvData("dpub"), salt: Data((lv["salt"] ?? "").utf8))
let lvSalted = lvSaltedKeys.key
check(lvKey.withUnsafeBytes { Data($0) } == lvData("key") && lvSalted.withUnsafeBytes { Data($0) } == lvData("keySalted"), "link vectors: the Pairing key, with and without the Setup code")
check(lvSaltedKeys.check.withUnsafeBytes { Data($0) } == lvData("key"), "link vectors: the Pairing check key is made without the Setup code")
let lvFrame = try Frame.seal(lv["cmd"] ?? "", key: lvKey, cid: lvData("cid"), boot: lvData("boot"), counter: UInt64(lv["ctr"] ?? "") ?? 0)
let lvSaltedFrame = try Frame.seal(lv["cmd"] ?? "", key: lvSalted, cid: lvData("cid"), boot: lvData("boot"), counter: UInt64(lv["ctr"] ?? "") ?? 0)
check(lvFrame.packet == lvData("frame") && lvSaltedFrame.packet == lvData("frameSalted"), "link vectors: a sealed command")
check((try? Frame.open(lvData("reply"), key: lvKey, cid: lvData("cid"), nonce: lvFrame.nonce)).map { String(decoding: $0, as: UTF8.self) } == lv["replyOut"], "link vectors: the reply opens")
let lvLink = Data(HMAC<SHA256>.authenticationCode(for: Data("tilt-hub-link".utf8), using: SymmetricKey(data: lvData("hubKey"))))
check(lvLink == lvData("linkKey"), "link vectors: the hub's link key")
let lvTime = Data(HMAC<SHA256>.authenticationCode(for: Data("hub-time".utf8) + lvData("boot") + Data((lv["timeMsg"] ?? "").utf8), using: SymmetricKey(data: lvLink))).prefix(16).hex
check(lvTime == lv["proofTime"], "link vectors: a proof")

// ---- Schedules on the controllers' slots (Shared/SchedulePlan.swift)
func emptySlots() -> [SchedSlot] { Array(repeating: .empty, count: 8) }
func apply(_ ws: [SlotWrite], to slots: inout [String: [SchedSlot]]) { for w in ws { slots[w.controller]![w.slot] = w.value } }
func both(_ slots: [String: [SchedSlot]]) -> [Schedule] { SchedulePlan.schedules(slots.keys.sorted().map { ($0, slots[$0]!) }) }

var rooms: [String: [SchedSlot]] = ["den": emptySlots(), "hall": emptySlots()]
let wake = Schedule(id: 42, days: 62, kind: 1, minute: 0, offset: 15, tilt: -100, ramp: 10,
                    targets: [BlindTarget(controller: "den", blind: 0), BlindTarget(controller: "den", blind: 2), BlindTarget(controller: "hall", blind: 1)])
let wakeWrites = try SchedulePlan.writes(wake, slots: rooms)
check(wakeWrites.count == 2 && wakeWrites.allSatisfy { $0.held == .empty }, "a new Schedule: each write says its slot held nothing")
apply(wakeWrites, to: &rooms)
check(both(rooms) == [wake], "a Schedule saved to two controllers loads back the same")
check(rooms["den"]![0].mask == 0b101 && rooms["hall"]![0].mask == 0b010 && rooms["hall"]![0].gid == 42, "one slot on each, same gid")

// legacy slot (gid 0): stable id, edited in place
var legacy: [String: [SchedSlot]] = ["den": emptySlots()]
legacy["den"]![3] = SchedSlot(on: 1, days: 127, mask: 1, min: 420, tilt: 0, kind: 0, off: 0, ramp: 0, gid: 0)
let first = both(legacy), again = both(legacy)
check(first.count == 1 && first[0].id == again[0].id && first[0].id == SchedulePlan.legacyId(controller: "den", slot: 3), "a gid-0 slot has the same id on every load")
var edited = first[0]; edited.minute = 450
let legacyWrites = try SchedulePlan.writes(edited, slots: legacy)
check(legacyWrites.map(\.held) == [SlotHeld(gid: 0, mask: 1)], "a slot from before ids: the write says it held id 0 and its blinds")
check(legacyWrites.count == 1 && legacyWrites[0].slot == 3 && legacyWrites[0].value.gid == edited.id, "editing a gid-0 slot rewrites that slot and gives it a gid")
apply(legacyWrites, to: &legacy)
check(both(legacy) == [edited] && legacy["den"]!.filter { $0.mask != 0 }.count == 1, "no duplicate after the edit")

// moving a Schedule's blinds to another controller clears the old slot
var moved = wake; moved.targets = [BlindTarget(controller: "hall", blind: 0)]
let movedWrites = try SchedulePlan.writes(moved, slots: rooms)
check(movedWrites.first { $0.controller == "hall" }?.held == SlotHeld(gid: 42, mask: 0b010), "an edit: the write says the slot held its id")
check(movedWrites.first { $0.controller == "den" }.map { $0.value == .empty && $0.held == SlotHeld(gid: 42, mask: 0b101) } == true, "a clear says the slot held the Schedule's id")
apply(movedWrites, to: &rooms)
check(rooms["den"]!.allSatisfy { $0.mask == 0 } && both(rooms) == [moved], "the old controller's slot is cleared")
apply(try SchedulePlan.writes(moved, delete: true, slots: rooms), to: &rooms)
check(both(rooms).isEmpty, "delete clears every slot")

// a full controller: nothing is written
var full: [String: [SchedSlot]] = ["den": emptySlots(), "hall": (0..<8).map { SchedSlot(on: 1, days: 127, mask: 1, min: $0, tilt: 0, kind: 0, off: 0, ramp: 0, gid: UInt32($0 + 100)) }]
do { _ = try SchedulePlan.writes(wake, slots: full); check(false, "a full controller throws") }
catch { check(error == .full(controller: "hall"), "the full controller is named") }
do { _ = try SchedulePlan.writes(wake, slots: ["den": emptySlots()]); check(false, "an unread controller throws") }
catch { check(error == .notRead(controller: "hall"), "the unread controller is named") }
full["hall"]![5].gid = 42                          // it already holds this Schedule: reuse that slot
check((try? SchedulePlan.writes(wake, slots: full))?.first { $0.controller == "hall" }?.slot == 5, "the slot already holding it is reused")
// a controller with 2 Ports: a target on a third Port is left out of its mask
let twoPorts = try SchedulePlan.writes(wake, slots: ["den": emptySlots(), "hall": emptySlots()], limits: ["den": ControllerLimits(ports: 2, slots: 8)])
check(twoPorts.first { $0.controller == "den" }?.value.mask == 0b001, "the mask follows the controller's Ports")
// a board with Port 1 only: Port 3's bit is left out of the mask
let onePortWrites = try SchedulePlan.writes(wake, slots: ["den": emptySlots(), "hall": emptySlots()], limits: ["den": onePort])
check(onePortWrites.first { $0.controller == "den" }?.value.mask == 0b001, "the mask leaves out a Port the board does not have")
// the controller's rule for a write that says what the slot held (firmware logic.h slotWriteAllowed), for the demo room
let e = SlotHeld.empty
check(SlotHeld.writeAllowed(now: e, held: e, write: SlotHeld(gid: 7, mask: 1)), "empty seen, empty now: allowed")
check(!SlotHeld.writeAllowed(now: SlotHeld(gid: 8, mask: 1), held: SlotHeld(gid: 7, mask: 1), write: SlotHeld(gid: 7, mask: 1)), "7 seen, 8 now: refused")
check(!SlotHeld.writeAllowed(now: e, held: SlotHeld(gid: 7, mask: 1), write: SlotHeld(gid: 8, mask: 1)) && SlotHeld.writeAllowed(now: e, held: SlotHeld(gid: 7, mask: 1), write: e),
      "7 seen, empty now: refused for a write of 8, allowed for a clear")
check(!SlotHeld.writeAllowed(now: SlotHeld(gid: 0, mask: 5), held: SlotHeld(gid: 0, mask: 3), write: SlotHeld(gid: 9, mask: 3)) &&
      SlotHeld.writeAllowed(now: SlotHeld(gid: 0, mask: 3), held: SlotHeld(gid: 0, mask: 3), write: SlotHeld(gid: 9, mask: 3)), "id 0: the blinds must match too")
check(SlotHeld.writeAllowed(now: SlotHeld(gid: 7, mask: 1), held: SlotHeld(gid: 8, mask: 2), write: SlotHeld(gid: 7, mask: 4)), "a write of 7 onto 7: allowed whatever was seen")
check(SlotHeld.writeAllowed(now: SlotHeld(gid: 7, mask: 0), held: e, write: SlotHeld(gid: 9, mask: 1)), "an id with mask 0 counts as empty")

// ---- the Light trigger: kinds 3 (when it gets light) and 4 (when it gets dark)
for kind in [3, 4] {
    var lit: [String: [SchedSlot]] = ["den": emptySlots(), "hall": emptySlots()]
    let s = Schedule(id: 77, days: 127, kind: kind, minute: 0, offset: -15, tilt: kind == 4 ? -100 : 0, ramp: 0,
                     targets: [BlindTarget(controller: "den", blind: 0), BlindTarget(controller: "hall", blind: 2)])
    let ws = try SchedulePlan.writes(s, slots: lit, panels: ["den": 1, "hall": 0])
    check(ws.allSatisfy { $0.value.kind == kind && $0.value.off == -15 }, "kind \(kind) is written as it is")
    apply(ws, to: &lit)
    check(both(lit) == [s], "kind \(kind) round-trips through the slots")
}
check(Schedule(kind: 3, offset: 0).whenText == "When it gets light" && Schedule(kind: 4, offset: 0).whenText == "When it gets dark", "the light triggers' names")
check(Schedule(kind: 4, offset: -15).whenText == "When it gets dark (15 min before sunset)", "a light trigger with an offset")
check(Schedule(kind: 3, offset: 30).whenText == "When it gets light (30 min after sunrise)", "a light trigger after sunrise")
check(Schedule(kind: 2, offset: -15).whenText == "15 min before sunset" && Schedule(kind: 1, offset: 0).whenText == "Sunrise", "sun times as before")
check(TiltWords.lastRun(why: 1, kind: 4, time: "5:42 PM") == "Last ran by light at 5:42 PM", "last ran: by light")
check(TiltWords.lastRun(why: 2, kind: 4, time: "6:30 PM") == "Last ran at 6:30 PM (no steady reading)", "last ran: fell back")
check(TiltWords.lastRun(why: 3, kind: 4, time: "5:01 PM") == "Last ran at sunset (no solar panel seen)", "last ran: no panel, sunset")
check(TiltWords.lastRun(why: 3, kind: 3, time: "7:01 AM") == "Last ran at sunrise (no solar panel seen)", "last ran: no panel, sunrise")
check(TiltWords.lastRun(why: 0, kind: 4, time: "") == nil, "never ran: no line")
let covers: Set<BlindTarget> = [BlindTarget(controller: "den", blind: 0), BlindTarget(controller: "hall", blind: 1)]
// panels: what each controller reported in "panel"; a controller missing from it runs older firmware (or was not read)
check(SchedulePlan.offersLight(kind: 2, targets: covers, panels: ["den": 0, "hall": 1]), "a covered controller with a panel: offered")
check(!SchedulePlan.offersLight(kind: 2, targets: covers, panels: ["den": 0, "hall": 0, "attic": 1]), "only a controller it does not cover has one: not offered")
check(!SchedulePlan.offersLight(kind: 0, targets: covers, panels: [:]), "older firmware (no panel field): not offered")
check(!SchedulePlan.offersLight(kind: 2, targets: covers, panels: ["hall": 1]), "one covered controller on older firmware: not offered, even with a panel on the other")
check(SchedulePlan.offersLight(kind: 4, targets: covers, panels: [:]), "a Schedule that already is a light trigger: offered, so it can be changed back")
// one new and one old controller: a light Schedule is never written to the old one (it would turn kind 3 into sunset)
let mixedSlots: [String: [SchedSlot]] = ["den": emptySlots(), "hall": emptySlots()]
let dawn = Schedule(id: 88, kind: 3, tilt: 0, targets: covers)
do { _ = try SchedulePlan.writes(dawn, slots: mixedSlots, panels: ["hall": 1]); check(false, "a light Schedule on an old controller throws") }
catch { check(error == .noLight(controller: "den"), "the old controller is named, and nothing is written") }
check((try? SchedulePlan.writes(dawn, slots: mixedSlots)) == nil, "no panel field known at all: refused")
check((try? SchedulePlan.writes(dawn, delete: true, slots: mixedSlots)) != nil, "deleting a light Schedule from an old controller is fine")
var toSunset = dawn; toSunset.kind = 2
check((try? SchedulePlan.writes(toSunset, slots: mixedSlots)) != nil, "changing it back to sunset writes to the old one too")
// ADR 0007: Tilt makes only Light Schedules; old clock and sun ones still show and can be turned off or deleted
check(SchedulePlan.kindsOffered(current: 3, isNew: true, light: true) == [3, 4], "a new Schedule: only the light kinds")
check(SchedulePlan.kindsOffered(current: 0, isNew: true, light: false).isEmpty, "a new Schedule with no light trigger offered: nothing to pick")
check(SchedulePlan.kindsOffered(current: 1, isNew: false, light: true) == [1, 3, 4], "an old sunrise Schedule keeps its own kind, and can become a light one")
check(SchedulePlan.kindsOffered(current: 0, isNew: false, light: false) == [0], "an old clock Schedule with no light offered: only its own kind")
check(SchedulePlan.kindsOffered(current: 4, isNew: false, light: true) == [3, 4], "a light Schedule: the light kinds")
check(TiltWords.kindName(0) == "At a time" && TiltWords.kindName(2) == "At sunset" && TiltWords.kindName(4) == "When it gets dark", "the Starts picker's names")
check(TiltWords.noPlace(["Dining room blinds"]) == "Will not run: no location on Dining room blinds. Tap Set Location below.", "the no-location warning names the controller")
check(TiltWords.homeAutomations.contains("Apple Home or Alexa") && TiltWords.noLightYet.contains("Apple Home or Alexa") && TiltWords.oldSchedule.contains("Apple Home"), "the screens point to the home app")
check(SchedulePlan.isOld(0) && SchedulePlan.isOld(1) && SchedulePlan.isOld(2) && !SchedulePlan.isOld(3) && !SchedulePlan.isOld(4), "clock and sun kinds are old")
// a controller with no location: sun and light Schedules would never run there, so they are not written
let noPlaceCfg = try JSONDecoder().decode(SchedConfig.self, from: Data(#"{"sched":[],"lat":null,"lon":null,"sun":[0,0]}"#.utf8))
check(noPlaceCfg.placeMissing, "sun [0,0] (as the Dining controller sent on 2026-11-27): no location")
check(!(try JSONDecoder().decode(SchedConfig.self, from: Data(#"{"sched":[],"sun":[1795780000,1795816000]}"#.utf8))).placeMissing, "a sunrise time: it has a location")
check(!(try JSONDecoder().decode(SchedConfig.self, from: Data(#"{"sched":[]}"#.utf8))).placeMissing, "no sun field: not judged")
check(SchedulePlan.missingPlace(dawn, noPlace: ["hall", "attic"]) == ["hall"], "only covered controllers with no location are named")
check(SchedulePlan.missingPlace(Schedule(kind: 0, targets: covers), noPlace: ["den", "hall"]).isEmpty, "a clock Schedule needs no location")
do { _ = try SchedulePlan.writes(dawn, slots: mixedSlots, panels: ["den": 1, "hall": 1], noPlace: ["hall"]); check(false, "a light Schedule with no location throws") }
catch { check(error == .noPlace(controller: "hall"), "the controller with no location is named, and nothing is written") }
var dawnOff = dawn; dawnOff.on = false
check((try? SchedulePlan.writes(dawnOff, slots: mixedSlots, panels: ["den": 1, "hall": 1], noPlace: ["hall"])) != nil, "turning it off is fine with no location")
check((try? SchedulePlan.writes(dawn, delete: true, slots: mixedSlots, noPlace: ["hall"])) != nil, "deleting it is fine with no location")
check((try? SchedulePlan.writes(dawn, slots: mixedSlots, panels: ["den": 1, "hall": 1], noPlace: ["attic"])) != nil, "no location only on a controller it does not cover: written")
let demoCfg = try JSONDecoder().decode(SchedConfig.self, from: await Demo.shared.answer(Api.config))
check(demoCfg.panelSeen && demoCfg.sched.contains { $0.kind == 4 && $0.mask != 0 }, "the demo room has a panel and a light Schedule")
// the demo room follows the controller's rule for a slot that changed (#372)
let demoRoom = ControllerClient(transport: Demo())
let demoBefore = try await demoRoom.schedules().sched
let five = SchedSlot(on: 1, days: 127, mask: 1, min: 0, tilt: 0, kind: 3, off: 0, ramp: 0, gid: 5)
do { try await demoRoom.setSchedule(slot: 0, five, held: SlotHeld(gid: 9, mask: 1)); check(false, "the demo refuses a write that expects another Schedule") }
catch { check(error is ScheduleChanged, "the demo answers the refusal (got \(error))") }
check(try await demoRoom.schedules().sched == demoBefore, "a refused write changes nothing in the demo room")
try await demoRoom.setSchedule(slot: 0, five, held: SlotHeld(gid: 1, mask: 7))
try await demoRoom.setSchedule(slot: 1, five, held: .empty)
check(try await demoRoom.schedules().sched.prefix(2).map(\.gid) == [5, 5], "writes that saw what the slots hold are taken")

// ---- Scenes on the controllers (Shared/ScenePlan.swift), and their shared wire fixture
let scData = try Data(contentsOf: wireDir.appendingPathComponent("scenes.json"))
let scList = try JSONDecoder().decode(SceneList.self, from: scData)
check(scList.max == 16 && scList.sc.count == 2 && scList.sc[0].gid == 4_000_000_000 && scList.sc[0].name == "Movie \"night\"" && scList.sc[0].t == [-100, 0, -100], "the Scenes decode")
let sceneWrite = try String(contentsOf: wireDir.appendingPathComponent("scene_write.txt"), encoding: .utf8).trimmingCharacters(in: .whitespacesAndNewlines)
check(ControllerClient.sceneCommand(scList.sc[0]) == sceneWrite, "writing the first Scene back is the fixture's command")
try await fc.setScene(scList.sc[0])
check(await fake.sent.last == sceneWrite, "the client sends that command")
struct OldFirmware: ControllerTransport {
    var host: String { "old" }
    func move(to host: String) async {}
    func call(_ command: String) async throws -> Data { Data(#"{"ok":0,"err":"unknown command"}"#.utf8) }
}
check(try await ControllerClient(transport: OldFirmware()).scenes() == nil, "firmware without Scenes: nil, not an error")
let demoScenes = try await demo.scenes() ?? []
check(demoScenes.map(\.name) == ["Morning", "Movie"], "the demo room keeps two sample Scenes")

let atDen = { (b: Int) in BlindTarget(controller: "den", blind: b) }, atHall = { (b: Int) in BlindTarget(controller: "hall", blind: b) }
var homeScenes: [String: [SceneSlot]] = ["den": [], "hall": []]
func applyScenes(_ ws: [SceneWrite], to r: inout [String: [SceneSlot]]) {
    for w in ws { r[w.controller]!.removeAll { $0.gid == w.value.gid }; if w.value.mask != 0 { r[w.controller]!.append(w.value) } }
}
let movie = BlindScene(name: "Movie", symbol: "film", tilts: [atDen(0): -100, atDen(2): -50, atHall(1): 0], gid: 9, ver: 100)
applyScenes(try ScenePlan.writes(movie, read: homeScenes), to: &homeScenes)
check(homeScenes["den"]![0].mask == 0b101 && homeScenes["den"]![0].t == [-100, 0, -50] && homeScenes["hall"]![0].mask == 0b010, "a Scene is split by controller")
// A second phone (another Apple account, a Guest) has no copy: it sees the same Scene from the controllers alone.
let guestSees = ScenePlan.scenes(read: homeScenes, kept: [])
check(guestSees.count == 1 && guestSees[0].tilts == movie.tilts && guestSees[0].name == "Movie" && guestSees[0].gid == 9, "another phone puts the whole Scene back together")
check(guestSees[0].id == BlindScene.id(for: 9) && ScenePlan.scenes(read: homeScenes, kept: [])[0].id == guestSees[0].id, "the same id on every load (Shortcuts keep working)")
check(ScenePlan.scenes(read: homeScenes, kept: [movie])[0].id == movie.id, "the phone that made it keeps its own id")
// The second phone edits it: the newest name wins, and the first phone sees the change.
var renamed = guestSees[0]; renamed.name = "Film"; renamed.ver = 200; renamed.tilts[atHall(1)] = nil
applyScenes(try ScenePlan.writes(renamed, read: homeScenes), to: &homeScenes)
check(homeScenes["hall"]!.isEmpty, "a controller with no blinds left in the Scene loses its part")
let mine = ScenePlan.scenes(read: homeScenes, kept: [movie])
check(mine.count == 1 && mine[0].name == "Film" && mine[0].tilts == [atDen(0): -100, atDen(2): -50], "the first phone sees the other phone's edit")
// Mixed versions (a save that reached only one controller): the newest name, each controller's own tilts.
var split = homeScenes; split["hall"] = [SceneSlot(gid: 9, ver: 150, name: "Old", sym: "moon", mask: 1, t: [30, 0, 0])]
let mixed = ScenePlan.scenes(read: split, kept: [])
check(mixed[0].name == "Film" && mixed[0].tilts[atHall(0)] == 30, "mixed versions: the newest name, every controller's tilts")
// A controller that did not answer: the phone's copy fills in its part; saving needs it.
let away = ScenePlan.scenes(read: ["den": homeScenes["den"]!], kept: [movie])
check(away[0].tilts[atHall(1)] == 0 && away[0].tilts[atDen(2)] == -50, "a controller that did not answer: its part comes from the phone's copy")
check((try? ScenePlan.writes(movie, read: ["den": []])) == nil, "saving a Scene with blinds on a controller that did not answer is refused")
check((try? ScenePlan.writes(movie, read: ["den": []], localOnly: ["hall"]))?.count == 1, "old firmware: its part stays on the phone, the rest is saved")
// a board with Port 1 only (#386): a missing Port's bit and tilt are never written into a Scene
let sawn = BlindScene(name: "Sawn", tilts: [BlindTarget(controller: "den", blind: 0): 30, BlindTarget(controller: "den", blind: 2): -50], gid: 9)
let sawnWrite = (try? ScenePlan.writes(sawn, read: ["den": []], limits: ["den": ControllerLimits(ports: 3, slots: 8, there: 1)]))?.first?.value
check(sawnWrite?.mask == 0b001 && sawnWrite?.t == [30, 0, 0], "a Scene on a one-port board: only Port 1 is written (got \(String(describing: sawnWrite)))")
// Names: kept as typed (quotes, curly apostrophe, accents, emoji), cut like the controller cuts them (wire.h keptName).
check(ScenePlan.fitName("Mom\u{2019}s caf\u{E9} \u{1F3AC}") == "Mom\u{2019}s caf\u{E9} \u{1F3AC}" && ScenePlan.fitName("Movie \"night\"") == "Movie \"night\"", "a Scene name is kept as typed")
check(ScenePlan.fitName(String(repeating: "x", count: 46) + "\u{1F3AC}") == String(repeating: "x", count: 46), "a name that does not fit is cut before the character, at 47 bytes")
check(ScenePlan.fitName("a\nb ") == "ab" && ScenePlan.limitName("ab ") == "ab ", "control characters dropped; trailing spaces only trimmed on save")
// Blind and controller names: the same rule (NameRule, the twin of firmware wire.h keptName).
check(NameRule.blindBytes == 19 && NameRule.controllerBytes == 23, "the name sizes the controller keeps (store.h name[20], name[24])")
check(NameRule.fit("Mom\u{2019}s caf\u{E9}", bytes: NameRule.blindBytes) == "Mom\u{2019}s caf\u{E9}", "a blind name with a curly apostrophe and an accent is kept")
check(NameRule.fit(String(repeating: "x", count: 16) + "\u{1F3AC}", bytes: 19) == String(repeating: "x", count: 16), "a name one emoji too long is cut before the emoji")
check(NameRule.limit("Den ", bytes: 23) == "Den " && NameRule.fit("Den ", bytes: 23) == "Den", "limit keeps a trailing space while typing, fit drops it")
check(NameRule.fit("a\u{7}b\tc", bytes: 23) == "abc", "control characters dropped")
// The same list as firmware/blinds_matter/test/logic_test.cpp (keptName): both sides keep the same bytes.
let nameCases: [(String, Int, String)] = [
    ("Left", 19, "Left"),
    ("Mom\u{2019}s caf\u{E9}", 19, "Mom\u{2019}s caf\u{E9}"),
    ("Cr\u{E8}me br\u{FB}l\u{E9}e", 19, "Cr\u{E8}me br\u{FB}l\u{E9}e"),
    ("Living Room Left \u{1F3AC}", 19, "Living Room Left"),
    (String(repeating: "a", count: 30), 19, String(repeating: "a", count: 19)),
    ("Den \"Caf\u{E9}\"", 23, "Den \"Caf\u{E9}\""),
    ("Master Bedroom East \u{1F3AC}", 23, "Master Bedroom East"),
    (String(repeating: "b", count: 30), 23, String(repeating: "b", count: 23)),
]
for (typed, bytes, kept) in nameCases { check(Array(NameRule.fit(typed, bytes: bytes).utf8) == Array(kept.utf8), "\(typed): kept as the controller keeps it") }
// A phone's name in the People list: the same rule, 19 bytes (ClientKey and HubKey name[20]).
check(NameRule.phoneBytes == 19, "the phone name size a controller and the Tilt Hub keep")
check(NameRule.fit("O\u{2019}Brien", bytes: NameRule.phoneBytes) == "O\u{2019}Brien", "a phone name with a curly apostrophe is kept")
check(NameRule.fit(String(repeating: "y", count: 16) + "\u{1F3AC}", bytes: NameRule.phoneBytes) == String(repeating: "y", count: 16), "a phone name one emoji too long is cut before the emoji")
check(Api.rename(cid: "a1", to: "O\u{2019}Brien") == "/api/keyname?cid=a1&name=O%E2%80%99Brien", "a controller rename keeps the curly apostrophe")
check(HubApi.rename(to: "O\u{2019}Brien") == "/api/keyname?name=O%E2%80%99Brien", "a hub rename: only this phone, no cid")
let keysData = try Data(contentsOf: wireDir.appendingPathComponent("keys.json"))
struct KeysAnswer: Decodable { let keys: [PhoneKey] }
let fixKeys = try JSONDecoder().decode(KeysAnswer.self, from: keysData).keys
check(fixKeys.count == 3 && fixKeys[0].name == "Mom\u{2019}s \"caf\u{E9}\"" && fixKeys[0].me == 1 && fixKeys[0].owner == 1, "wire/keys.json: the owner's name as typed, this phone")
check(fixKeys[1].name == "Den\\Kid" && fixKeys[2].wait == 1 && fixKeys[2].code == "0427", "wire/keys.json: a backslash in a name, a Join request with its code")
// Made while its controller could not keep Scenes yet (old firmware): after the update it is kept, not taken for deleted.
let onPhone = BlindScene(name: "Read", symbol: "book", tilts: [atHall(0): 40], gid: 77, ver: 300)
let afterUpdate = ScenePlan.scenes(read: ["den": [], "hall": []], kept: [onPhone])
check(afterUpdate == [onPhone], "a Scene never on a controller survives the controller's update (to be put there)")
check(ScenePlan.scenes(read: homeScenes, kept: [])[0].seen, "a Scene read from a controller counts as seen")
// Deleted on another phone: gone here too.
applyScenes(try ScenePlan.writes(mine[0], delete: true, read: homeScenes), to: &homeScenes)
check(homeScenes["den"]!.isEmpty && ScenePlan.scenes(read: homeScenes, kept: mine).isEmpty, "a Scene deleted on another phone is gone here too")
// A Scene from before the controllers kept them (an older app's copy, no gid): kept, to be put on the controllers.
let oldCopy = Data(#"[{"id":"7A1C2B3D-0000-4000-8000-000000000001","name":"Morning","symbol":"sunrise","tilts":[{"controller":"den","blind":0},0]}]"#.utf8)
if let olds = try? JSONDecoder().decode([BlindScene].self, from: oldCopy) {
    check(olds[0].gid == 0 && ScenePlan.scenes(read: homeScenes, kept: olds) == olds, "an older app's Scenes load, not yet on the controllers")
} else { check(false, "an older app's Scenes decode") }
let fullScenes = Array(repeating: SceneSlot(gid: 1, ver: 1, name: "x", sym: "", mask: 1, t: [0, 0, 0]), count: 16)
check((try? ScenePlan.writes(movie, read: ["den": fullScenes, "hall": []])) == nil, "a controller with 16 Scenes takes no new one")

// ---- Bluetooth setup (Shared/Bluetooth.swift): the same frames as Frame
final class FakeRadio: @unchecked Sendable {      // a controller in setup mode, answering over Bluetooth
    var written: [Data] = []
    let lock = NSLock()
    func exchange(_ d: Data) -> Data {
        lock.lock(); defer { lock.unlock() }
        written.append(d)
        guard d.first == UInt8(ascii: "X") else { return Data("4{}".utf8) }
        let nonce = d.dropFirst(9).prefix(12)
        let command = try! AES.GCM.open(AES.GCM.SealedBox(nonce: AES.GCM.Nonce(data: nonce), ciphertext: d.dropFirst(21).dropLast(16), tag: d.suffix(16)),
                                        using: fkey, authenticating: Data("blinds-v1".utf8) + fcid)
        let c = String(decoding: command, as: UTF8.self)
        let answer = #"{"ok":1}"#
        let rn = Data(repeating: 7, count: 12)
        let box = try! AES.GCM.seal(Data(answer.utf8), using: fkey, nonce: AES.GCM.Nonce(data: rn), authenticating: Data("blinds-v1r".utf8) + fcid + nonce)
        return Data("2".utf8) + rn + box.ciphertext + box.tag
    }
}
let radio = FakeRadio()
let wire = BluetoothWire { radio.exchange($0) }
let bp = Paired(cid: fcid, key: fkey, owner: true)
let ble = wire.client(bp, boot: fboot, clock: { 1795319000123 })
try await ble.go(blind: 0, tilt: 50)
check(radio.written.first == Data("X".utf8) + fpkt, "a Bluetooth command is 'X' + the same frame as Frame.seal")
_ = try? await ble.state()
check(radio.written.last.map { $0.dropFirst(13).prefix(8).hex } == "000001a20159ec3c", "the counter rises when the clock does not")

// ---- Apple Home in one tap (issue #50): the code goes to Apple's add screen as a Matter payload
// The Matter spec's example device: passcode 20202021, discriminator 3840.
let specQR = "MT:-24J0AFN00KA0648G00", specCode = "34970112332"
let sp = HomeSetup.payload(qr: specQR, code: specCode)
check(sp?.setupPasscode == 20202021 && sp?.discriminator == 3840, "the Matter spec's example QR reads as passcode 20202021, discriminator 3840")
check(HomeSetup.payload(qr: specQR, code: "3497-011-2332") != nil, "the typed code may have dashes and spaces")
check(HomeSetup.payload(qr: specQR, code: "") != nil, "no typed code: the QR alone is enough")
// A code made by Apple's own Matter library, as the hub makes its own.
let made = MTRSetupPayload(setupPasscode: 31415926, discriminator: 1234)
if let q = made.qrCodeString(), let m = made.manualEntryCode() {
    check(HomeSetup.payload(qr: q, code: m)?.setupPasscode == 31415926, "a QR and typed code made together are accepted")
    check(HomeSetup.payload(qr: q, code: specCode) == nil, "a typed code with another passcode: refused (the app shows the code instead)")
} else { check(false, "Apple's Matter library made a QR and a typed code") }
check(HomeSetup.payload(qr: "", code: specCode) == nil, "no QR: no request")
check(HomeSetup.payload(qr: "MT:not-a-code", code: "") == nil, "a broken QR: no request")
check(HomeSetup.payload(qr: "X-HM://0024ABCDE1234", code: "") == nil, "a HomeKit (not Matter) code: no request")
// "Added to Apple Home": the hub's own word is not enough (Apple leaves its iCloud Keychain connection behind when the
// hub is removed in the Home app, 2026-11-23), so it is checked against Apple Home's accessories.
let keychain = HomeSetup.HubHome(node: "00000000A1B2C3D4", vendor: 4996), home = HomeSetup.HubHome(node: "0000000012345678", vendor: 4937)
check(!HomeSetup.inHome(hubSays: true, hubHomes: [keychain], appleNodes: [0x99, 0x42]), "removed in the Home app, only the Keychain connection left: not added")
check(HomeSetup.inHome(hubSays: true, hubHomes: [keychain, home], appleNodes: [0x12345678]), "Apple Home has an accessory with the hub's ID: added")
check(HomeSetup.inHome(hubSays: true, hubHomes: [keychain, home], appleNodes: [0x77]), "both of Apple's connections there (Apple 4937 and Keychain 4996), IDs not matching: still added")
check(HomeSetup.inHome(hubSays: true, hubHomes: [keychain, .init(node: "0000000012345678", vendor: 4996)], appleNodes: [0x77]), "two Apple Keychain-numbered connections: still added")
check(!HomeSetup.inHome(hubSays: true, hubHomes: [keychain, .init(node: "00000000000000AA", vendor: 4447)], appleNodes: [0x77]), "the Keychain leftover plus another maker's home (Alexa): not in Apple Home")
check(!HomeSetup.inHome(hubSays: false, hubHomes: [], appleNodes: [0x12345678]) && HomeSetup.inHome(hubSays: true, hubHomes: [], appleNodes: []), "a hub too old to give its IDs: its own word")
check(HomeSetup.inHome(hubSays: true, hubHomes: [home], appleNodes: nil) && !HomeSetup.inHome(hubSays: false, hubHomes: [home], appleNodes: nil), "no Home access: the hub's own word")
check(HomeSetup.inHome(hubSays: true, hubHomes: [.init(node: "not hex", vendor: 4996)], appleNodes: [0x12345678]), "an ID that can't be read is skipped (then the hub's own word)")
check(!HomeSetup.inHome(hubSays: true, hubHomes: [home], appleNodes: []), "no accessories in Apple Home: not added")

// "Added to Alexa": a home connection made by Amazon (4631), seen on the owner's hub as "Alexa-4" (2026-11-24).
let alexa = HomeSetup.HubHome(node: "07C60AA8A4CB54F0", vendor: 4631)
check(HomeSetup.inAlexa(hubHomes: [keychain, home, alexa]), "Apple Home and Alexa both: in Alexa")
check(!HomeSetup.inAlexa(hubHomes: [keychain, home]), "Apple's two connections only: not in Alexa")
check(!HomeSetup.inAlexa(hubHomes: []) && !HomeSetup.inAlexa(hubHomes: [.init(node: nil, vendor: nil)]), "no homes, or a hub too old to give makers: not in Alexa")
check(!HomeSetup.inAlexa(hubHomes: [.init(node: "00000000000000AA", vendor: 4447)]), "another maker's home: not Alexa")
check(!HomeSetup.inHome(hubSays: true, hubHomes: [alexa], appleNodes: [0x77]), "in Alexa only: not in Apple Home")
// ---- the Tilt Hub client (Shared/HubClient.swift, issue #82): commands, answers, the demo hub
/// What a fake device was sent, in order, across devices (to check the order of a flow).
final class Recorder: @unchecked Sendable {
    private let lock = NSLock(); private var items: [String] = []
    func add(_ s: String) { lock.lock(); items.append(s); lock.unlock() }
    var all: [String] { lock.lock(); defer { lock.unlock() }; return items }
    func count(_ prefix: String) -> Int { all.filter { $0.hasPrefix(prefix) }.count }
}
final class Cell<T>: @unchecked Sendable {
    private let lock = NSLock(); private var v: T
    init(_ v: T) { self.v = v }
    var value: T { get { lock.lock(); defer { lock.unlock() }; return v } set { lock.lock(); v = newValue; lock.unlock() } }
}
/// A hub or controller that answers from a script and writes what it was sent to a Recorder.
struct ScriptedDevice: ControllerTransport {
    let name: String, log: Recorder, address: String
    let answer: @Sendable (String) -> String
    var host: String { address }
    func move(to host: String) async {}
    func call(_ c: String) async throws -> Data { log.add("\(name) \(c)"); return Data(answer(c).utf8) }
}
func cmdPath(_ c: String) -> String { String(c.split(separator: "?").first ?? "") }

check(HubApi.info == "/api/info" && HubApi.network == "/api/net" && HubApi.homeCode == "/api/homecode" && HubApi.shareCode == "/api/sharecode", "hub reading commands")
check(HubApi.backup(id: "a1") == "/api/backup?id=a1" && HubApi.replace(old: "a1", new: "b2") == "/api/replace?old=a1&new=b2", "backup and replace")
check(HubApi.allowUpload(controller: "a1") == "/api/upload?id=a1" && HubApi.allowHubUpdate == "/api/hubupdate" && HubApi.resetPeople == "/api/resetpeople", "updates and people")
check(HubApi.base("10.0.0.2") == "10.0.0.2/hub" && HubApi.controller("a1", hubHost: "10.0.0.2") == "10.0.0.2/c/a1", "the hub's addresses")
check(Api.hubKey(cid: "0011") == "/api/hubkey?cid=0011", "tell a controller the hub's key")

// /api/info, from the shared fixture (in the shape of the hub's builder, firmware/tilt_hub/main/hub_api.h infoJson)
let hubInfoData = try Data(contentsOf: wireDir.appendingPathComponent("hub_info.json"))
let hi = try? JSONDecoder().decode(HubInfo.self, from: hubInfoData)
check(hi?.fw == "0.3.5" && hi?.ip == "192.168.1.40" && hi?.ch == 15 && hi?.home == 1 && hi?.homes?.first?.vendor == 4937, "hub_info.json: the hub's own fields")
check(hi?.c[0].name == "Den \"Caf\u{E9}\"", "hub_info.json: a controller name with quotes and an accent")
check(hi?.c.count == 2 && hi?.c[0].hubCid == "0011223344556677" && hi?.c[0].own == 1 && hi?.c[0].signal == -61, "hub_info.json: a controller on the hub")
check(hi?.c[0].chg == 1 && hi?.c[0].src == 2 && hi?.c[1].chg == nil && hi?.c[1].src == nil, "hub_info.json: on the cable and its Power source, and nothing said by an older controller")
check(hi?.c[1].notResponding == true && hi?.c[1].signal == nil && hi?.c[1].ota == 4 && hi?.c[1].otaErr == "the controller stopped answering", "hub_info.json: a silent controller whose update failed")
check(hi?.new.first?.ble == "aa:bb:cc:dd:ee:ff", "hub_info.json: a new controller nearby")
let renamedKey = Data(String(decoding: hubInfoData, as: UTF8.self).replacingOccurrences(of: "\"seenS\"", with: "\"seen\"").utf8)
check((try? JSONDecoder().decode(HubInfo.self, from: renamedKey)) == nil, "a renamed key in /api/info fails to decode (not silently nil)")
let noHomes = #"{"ok":1,"fw":"0.2.3","up":1,"ip":"x","wifi":0,"ch":11,"c":[],"new":[]}"#
check((try? JSONDecoder().decode(HubInfo.self, from: Data(noHomes.utf8)))?.homes == nil, "a hub from before homes (0.2.6) still decodes")

let hlog = Recorder()
let hc = HubClient(transport: ScriptedDevice(name: "hub", log: hlog, address: "10.0.0.2/hub") { c in
    switch cmdPath(c) {
    case HubApi.homeCode: #"{"ok":0,"err":"a home app is adding the Tilt Hub right now: try again in a minute"}"#
    case HubApi.shareCode: #"{"ok":1,"code":"12345678901","qr":"MT:X","mins":15,"first":1,"homes":[],"home":0}"#
    case HubApi.network: #"{"ok":1,"ds":"0e08"}"#
    case "/api/revoke": #"{"ok":0,"err":"you cannot remove yourself"}"#
    default: #"{"ok":1}"#
    }
})
do { _ = try await hc.homeCode(); check(false, "a refused home code throws") }
catch { check(error.localizedDescription == "A home app is adding the Tilt Hub right now: try again in a minute", "the hub's reason is passed on") }
let share = try? await hc.shareCode()
check(share?.code == "12345678901" && share?.first == true && share?.mins == 15, "a share code is decoded")
check((try? await hc.network()) == "0e08", "the hub's network")
do { try await hc.revoke(cid: "aa"); check(false, "a refused remove throws") } catch { check(error.localizedDescription == "You cannot remove yourself", "a refusal is the hub's words") }
try? await hc.letIn(cid: "bb", owner: false, access: .all); try? await hc.allowUpload(for: "a1")
check(hlog.all.suffix(2) == ["hub /api/approve?cid=bb&ok=1&owner=0&all=1", "hub /api/upload?id=a1"], "the hub client builds the commands")

let dh = HubClient.make(host: Demo.host, cid: Data(), key: SymmetricKey(size: .bits256))
let dinfo = try? await dh.info()
check(dinfo?.c.first?.id == Demo.id && dinfo?.c.first?.hubCid == DemoHub.hubCid, "the demo hub decodes as a hub, with the demo room on it")
let dme = (try? await dh.people())?.first?.me, dnet = try? await dh.network()
check(dme == 1 && dnet != nil, "the demo hub answers people and its network")
check((try? await dh.homeCode()) == nil, "the demo hub has no Apple Home")

// ---- adding a controller to the hub (Shared/ControllerOnboarding.swift)
let hubCidOnNew = "00112233aabbccdd"
func hubInfoJSON(_ id: String, hubCid: String?, ota: Int = 0, pct: Int = 0, err: String? = nil) -> String {
    #"{"ok":1,"fw":"0.3.5","up":9,"ip":"10.0.0.2","wifi":-50,"ch":15,"c":[{"id":"\#(id)","name":"Den","fw":"2.2.1","key":1,"seenS":1,"pct":80,"low":0,"rssi":-60,"lqi":3,"ota":\#(ota),"otaPct":\#(pct)"#
        + (err.map { #","otaErr":"\#($0)""# } ?? "") + (hubCid.map { #","hubCid":"\#($0)""# } ?? "") + #","own":1}],"new":[]}"#
}
func stateJSON(_ hkey: Int) -> String { #"{"v":"2.2.1","name":"Den","batt":{"v":3.9,"pct":80,"st":"battery","low":0},"closeUp":1,"sync":0,"mv":-1,"hkey":\#(hkey),"b":[]}"# }
/// A controller on the hub whose people include the hub's request (waiting until approved).
func controllerOnHub(_ log: Recorder, hubWaiting: Cell<Bool>, hkey: Cell<Int>) -> ControllerClient {
    ControllerClient(transport: ScriptedDevice(name: "ctrl", log: log, address: "10.0.0.2/c/new1") { c in
        switch cmdPath(c) {
        case Api.keys: return #"{"keys":[{"cid":"aa","name":"Me","owner":1,"me":1,"wait":0},{"cid":"\#(hubCidOnNew)","name":"Tilt Hub","owner":0,"me":0,"wait":\#(hubWaiting.value ? 1 : 0)}]}"#
        case "/api/approve": hubWaiting.value = false; return #"{"ok":1}"#
        case "/api/hubkey": hkey.value = 1; return #"{"ok":1}"#
        case Api.state: return stateJSON(hkey.value)
        default: return #"{"ok":1}"#
        }
    })
}
struct TestStore: ControllerStore {
    let log: Recorder, client: ControllerClient
    func adopt(_ h: Hello, host: String, paired: Paired) async -> ControllerClient { log.add("adopt \(host)"); return client }
}
func fakeHello(_ id: String, boot: String, net: String?) -> Hello { Hello(id: id, name: "Den", fw: "2.2.1", boot: boot, img: "aaa", owned: 1, home: nil, net: net, hub: nil) }
func collect<S>(_ stream: AsyncThrowingStream<S, Error>) async -> (steps: [S], error: Error?) {
    var steps: [S] = []
    do { for try await s in stream { steps.append(s) }; return (steps, nil) } catch { return (steps, error) }
}

// A controller that started on Wi-Fi firmware, restored from a replaced controller's backup
let olog = Recorder()
let backupHex = String(repeating: "ab", count: 200)       // two pieces of 128 bytes and 72
let ohub = HubClient(transport: ScriptedDevice(name: "hub", log: olog, address: "10.0.0.2/hub") { c in
    switch cmdPath(c) {
    case HubApi.network: #"{"ok":1,"ds":"0e08"}"#
    case "/api/backup": #"{"ok":1,"d":"\#(backupHex)"}"#
    case HubApi.info: hubInfoJSON("new1", hubCid: hubCidOnNew)
    default: #"{"ok":1}"#
    }
})
let looks = Cell(0)
let onb = ControllerOnboarding(transport: ScriptedDevice(name: "ble", log: olog, address: "bluetooth") { _ in #"{"ok":1}"# },
                               store: TestStore(log: olog, client: controllerOnHub(olog, hubWaiting: Cell(true), hkey: Cell(0))),
                               hello: fakeHello("new1", boot: "0a0b0c0d", net: nil), paired: Paired(cid: fcid, key: fkey, owner: true),
                               look: { host in looks.value += 1; olog.add("look \(host)"); return looks.value < 3 ? nil : fakeHello("new1", boot: "11223344", net: "thread") },
                               sleep: { _ in }, leftBluetooth: { olog.add("left bluetooth") })
let run1 = await collect(onb.run(restore: "old1", hub: ohub, hubHost: "10.0.0.2"))
check(run1.error == nil && run1.steps == [.gettingNetwork, .restoring, .joining, .waitingOnHub, .lettingHubIn, .done], "onboarding steps, in order (\(run1.steps), \(run1.error?.localizedDescription ?? "-"))")
let onbExpected = ["hub /api/net", "hub /api/backup?id=old1",
                "ble /api/restore?o=0&d=\(String(repeating: "ab", count: 128))", "ble /api/restore?o=128&d=\(String(repeating: "ab", count: 72))&end=1",
                "ble /api/hubjoin?ds=0e08", "ble /api/swapfw", "left bluetooth",
                "look 10.0.0.2/c/new1", "look 10.0.0.2/c/new1", "look 10.0.0.2/c/new1", "adopt 10.0.0.2/c/new1",
                "hub /api/info", "ctrl /api/keys", "ctrl /api/approve?cid=\(hubCidOnNew)&ok=1&owner=0", "ctrl /api/hubkey?cid=\(hubCidOnNew)",
                "hub /api/have?id=new1&cid=\(fcid.hex)", "hub /api/replace?old=old1&new=new1"]
check(olog.all == onbExpected, "restore before joining, wait for it on the hub, keep it, let the hub in, take over the old one's place\n  got \(olog.all.map { String($0.prefix(60)) })")

// A controller already on its Thread firmware, set up with a backup: restarted once, so its own Matter endpoints are
// rebuilt for the restored Home layout (the hub's tiles do not wait for this)
let tlog = Recorder()
let thub = HubClient(transport: ScriptedDevice(name: "hub", log: tlog, address: "10.0.0.2/hub") { c in
    switch cmdPath(c) {
    case HubApi.network: #"{"ok":1,"ds":"0e08"}"#
    case "/api/backup": #"{"ok":1,"d":"\#(backupHex)"}"#
    case HubApi.info: hubInfoJSON("new1", hubCid: hubCidOnNew)
    default: #"{"ok":1}"#
    }
})
let tonb = ControllerOnboarding(transport: ScriptedDevice(name: "ble", log: tlog, address: "bluetooth") { _ in #"{"ok":1}"# },
                                store: TestStore(log: tlog, client: controllerOnHub(tlog, hubWaiting: Cell(true), hkey: Cell(0))),
                                hello: fakeHello("new1", boot: "0a0b0c0d", net: "thread"), paired: Paired(cid: fcid, key: fkey, owner: true),
                                look: { _ in fakeHello("new1", boot: "11223344", net: "thread") },
                                sleep: { _ in }, leftBluetooth: { tlog.add("left bluetooth") })
let trun = await collect(tonb.run(restore: "old1", hub: thub, hubHost: "10.0.0.2"))
check(trun.error == nil && trun.steps == [.gettingNetwork, .restoring, .joining, .waitingOnHub, .lettingHubIn, .done], "a restored Thread controller: steps, in order (\(trun.steps), \(trun.error?.localizedDescription ?? "-"))")
let tble = tlog.all.filter { $0.hasPrefix("ble ") || $0 == "left bluetooth" }
check(tble == ["ble /api/restore?o=0&d=\(String(repeating: "ab", count: 128))", "ble /api/restore?o=128&d=\(String(repeating: "ab", count: 72))&end=1",
               "ble /api/hubjoin?ds=0e08", "ble /api/reboot", "left bluetooth"],
      "a restored Thread controller: restore, join, one restart (no firmware switch), then off Bluetooth\n  got \(tble.map { String($0.prefix(60)) })")

// A Thread controller that did not reach the hub: the second try only waits for it again, at the hub's address then
let rlog = Recorder(), reachable = Cell(false)
let rhub = HubClient(transport: ScriptedDevice(name: "hub", log: rlog, address: "10.0.0.2/hub") { c in
    cmdPath(c) == HubApi.info ? hubInfoJSON("new1", hubCid: hubCidOnNew) : cmdPath(c) == HubApi.network ? #"{"ok":1,"ds":"0e08"}"# : #"{"ok":1}"#
})
let ronb = ControllerOnboarding(transport: ScriptedDevice(name: "ble", log: rlog, address: "bluetooth") { _ in #"{"ok":1}"# },
                                store: TestStore(log: rlog, client: controllerOnHub(rlog, hubWaiting: Cell(true), hkey: Cell(0))),
                                hello: fakeHello("new1", boot: "0a0b0c0d", net: "thread"), paired: Paired(cid: fcid, key: fkey, owner: true),
                                look: { host in rlog.add("look \(host)"); return reachable.value && host == "10.0.0.9/c/new1" ? fakeHello("new1", boot: "0a0b0c0d", net: "thread") : nil }, sleep: { _ in })
let rFirst = await collect(ronb.run(restore: nil, hub: rhub, hubHost: "10.0.0.2"))
check(rFirst.error?.localizedDescription.hasPrefix("It did not reach the hub.") == true && rFirst.steps.last == .waitingOnHub, "not on the hub: the reason is shown")
check(rlog.count("ble /api/hubjoin") == 1 && rlog.count("ble /api/swapfw") == 0 && rlog.count("ble /api/reboot") == 0, "a Thread controller joins without switching firmware or restarting")
reachable.value = true                               // and the hub got a new address on the Wi-Fi meanwhile
let rhub2 = HubClient(transport: ScriptedDevice(name: "hub2", log: rlog, address: "10.0.0.9/hub") { c in
    cmdPath(c) == HubApi.info ? hubInfoJSON("new1", hubCid: hubCidOnNew) : #"{"ok":1}"#
})
let rSecond = await collect(ronb.run(restore: nil, hub: rhub2, hubHost: "10.0.0.9"))
check(rSecond.error == nil && rSecond.steps == [.waitingOnHub, .lettingHubIn, .done], "the second try only waits for it on the hub")
check(rlog.count("hub /api/net") == 1 && rlog.count("ble ") == 1, "the hub's network is not asked for or sent again")
check(rlog.count("look 10.0.0.9/c/new1") == 1 && rlog.count("adopt 10.0.0.9/c/new1") == 1 && rlog.count("hub2 /api/info") >= 1 && !rlog.all.contains("adopt 10.0.0.2/c/new1"),
      "the second try waits, keeps it and lets the hub in at the hub's new address")

// The hub is let in exactly once (the setup flow and the app's model share admitHub)
let alog = Recorder(), waitingHub = Cell(true), knows = Cell(0)
let actrl = controllerOnHub(alog, hubWaiting: waitingHub, hkey: knows)
let ahub = HubClient(transport: ScriptedDevice(name: "hub", log: alog, address: "10.0.0.2/hub") { _ in hubInfoJSON("new1", hubCid: hubCidOnNew) })
let a1 = await ahub.admitHub(on: actrl, controllerId: "new1"), a2 = await ahub.admitHub(on: actrl, controllerId: "new1")
check(a1 == HubAdmission(hubCid: hubCidOnNew, done: true) && a2 == a1, "the hub's request is let in, and the second time it is already in")
check(alog.count("ctrl /api/approve") == 1 && alog.count("ctrl /api/hubkey") == 1, "approved once and its key told once (approve \(alog.count("ctrl /api/approve")), hubkey \(alog.count("ctrl /api/hubkey")))")
check(!alog.all.contains { $0.hasPrefix("ctrl /api/approve") && !$0.contains(hubCidOnNew) }, "only the hub's own request is let in")
let blog = Recorder()
let bctrl = controllerOnHub(blog, hubWaiting: Cell(false), hkey: Cell(0))      // let in before controllers knew the hub's key
let bhub = HubClient(transport: ScriptedDevice(name: "hub", log: blog, address: "10.0.0.2/hub") { _ in hubInfoJSON("new1", hubCid: hubCidOnNew) })
_ = await bhub.admitHub(on: bctrl, controllerId: "new1")
check(blog.count("ctrl /api/approve") == 0 && blog.count("ctrl /api/hubkey") == 1, "already in, the controller not told: only the key is told")
let slog = Recorder()                                // the controller's state cannot be read: not done, so it is asked again
let sctrl = ControllerClient(transport: ScriptedDevice(name: "ctrl", log: slog, address: "10.0.0.2/c/new1") { c in
    cmdPath(c) == Api.keys ? #"{"keys":[{"cid":"\#(hubCidOnNew)","name":"Tilt Hub","owner":0,"me":0,"wait":0}]}"# : "not json"
})
check(await bhub.admitHub(on: sctrl, controllerId: "new1") == HubAdmission(hubCid: hubCidOnNew, done: false), "a state that cannot be read is not done")
let nhub = HubClient(transport: ScriptedDevice(name: "hub", log: blog, address: "10.0.0.2/hub") { _ in hubInfoJSON("new1", hubCid: nil) })
check(await nhub.admitHub(on: bctrl, controllerId: "new1") == HubAdmission(hubCid: nil, done: false), "the hub has not asked yet: nothing is let in")

// Taking the old controller's place (/api/replace, issue #362): tried again, checked on the hub, and a failure is told
/// A hub or controller whose answer can be lost on the way: nil throws, as a dropped link does.
struct LossyDevice: ControllerTransport {
    let name: String, log: Recorder, address: String
    let answer: @Sendable (String) -> String?
    var host: String { address }
    func move(to host: String) async {}
    func call(_ c: String) async throws -> Data {
        log.add("\(name) \(c)")
        guard let a = answer(c) else { throw TiltError("The Tilt Hub did not answer.") }
        return Data(a.utf8)
    }
}
/// /api/info listing these controllers (each with the hub's key on it, so the hub is let in on the new one).
func hubListing(_ ids: [String]) -> String {
    let members = ids.map { id in
        #"{"id":"\#(id)","name":"Den","fw":"2.2.1","key":2,"seenS":1,"pct":80,"low":0,"rssi":-60,"lqi":3,"ota":0,"otaPct":0,"hubCid":"\#(hubCidOnNew)","own":1}"#
    }
    return #"{"ok":1,"fw":"0.3.5","up":9,"ip":"10.0.0.2","wifi":-50,"ch":15,"c":[\#(members.joined(separator: ","))],"new":[]}"#
}
/// A hub whose /api/replace answers in turn from `replies` (nil: the answer is lost; the last one repeats) and whose
/// /api/info lists `listed`.
func replaceHub(_ log: Recorder, replies: [String?], listed: [String]) -> HubClient {
    let left = Cell(replies)
    return HubClient(transport: LossyDevice(name: "hub", log: log, address: "10.0.0.2/hub") { c in
        switch cmdPath(c) {
        case HubApi.network: return #"{"ok":1,"ds":"0e08"}"#
        case "/api/backup": return #"{"ok":1,"d":"\#(backupHex)"}"#
        case HubApi.info: return hubListing(listed)
        case "/api/replace":
            var r = left.value; let first = r.count > 1 ? r.removeFirst() : r[0]; left.value = r
            return first
        default: return #"{"ok":1}"#
        }
    })
}
/// A Thread controller set up with a backup, that reaches the hub at once.
func replaceOnboarding(_ log: Recorder) -> ControllerOnboarding {
    ControllerOnboarding(transport: ScriptedDevice(name: "ble", log: log, address: "bluetooth") { _ in #"{"ok":1}"# },
                         store: TestStore(log: log, client: controllerOnHub(log, hubWaiting: Cell(true), hkey: Cell(0))),
                         hello: fakeHello("new1", boot: "0a0b0c0d", net: "thread"), paired: Paired(cid: fcid, key: fkey, owner: true),
                         look: { _ in fakeHello("new1", boot: "11223344", net: "thread") }, sleep: { _ in })
}
let busy = #"{"ok":0,"err":"the hub is updating a controller"}"#
// The hub refuses every time, and still lists the old one: five tries, then the Owner is told why
let xlog = Recorder(), xonb = replaceOnboarding(xlog)
let xrun = await collect(xonb.run(restore: "old1", hub: replaceHub(xlog, replies: [busy], listed: ["new1", "old1"]), hubHost: "10.0.0.2"))
let xwhy = xrun.error?.localizedDescription ?? ""
check(xwhy.contains("did not take the old controller's place") && xwhy.contains("The hub is updating a controller") && !xrun.steps.contains(.done),
      "a replace the hub keeps refusing fails the setup with the hub's reason (\(xwhy), \(xrun.steps))")
check(xlog.count("hub /api/replace") == 5, "the replace is tried 5 times (got \(xlog.count("hub /api/replace")))")
// The hub refuses once, then takes it
let ylog = Recorder()
let yrun = await collect(replaceOnboarding(ylog).run(restore: "old1", hub: replaceHub(ylog, replies: [busy, #"{"ok":1}"#], listed: ["new1", "old1"]), hubHost: "10.0.0.2"))
check(yrun.error == nil && yrun.steps.last == .done && ylog.count("hub /api/replace") == 2, "refused once, taken the second time: done, sent twice (\(ylog.count("hub /api/replace")))")
// The answer is lost, and the hub shows it took the place: done, not sent again
let zlog = Recorder()
let zrun = await collect(replaceOnboarding(zlog).run(restore: "old1", hub: replaceHub(zlog, replies: [nil, #"{"ok":1}"#], listed: ["new1"]), hubHost: "10.0.0.2"))
check(zrun.error == nil && zrun.steps.last == .done && zlog.count("hub /api/replace") == 1, "a lost answer, and the hub lists only the new one: done, sent once (\(zlog.count("hub /api/replace")))")
// A backup of a controller that held no place on the hub: "unknown controller" is not an error
let nolog = Recorder()
let norun = await collect(replaceOnboarding(nolog).run(restore: "old1", hub: replaceHub(nolog, replies: [#"{"ok":0,"err":"unknown controller"}"#], listed: ["new1"]), hubHost: "10.0.0.2"))
check(norun.error == nil && norun.steps.last == .done, "no place to take: the restore alone is the job (\(norun.error?.localizedDescription ?? "-"))")
// A lost answer every time, and the hub still lists the old one: the Owner is told the hub did not answer
let wlog = Recorder()
let wrun = await collect(replaceOnboarding(wlog).run(restore: "old1", hub: replaceHub(wlog, replies: [nil], listed: ["new1", "old1"]), hubHost: "10.0.0.2"))
check(wrun.error?.localizedDescription.contains("(the Tilt Hub did not answer)") == true, "no answer at all: said so (\(wrun.error?.localizedDescription ?? "-"))")
// A second try after a failed one, with the picker changed: it only waits, and takes the place of the backup it restored
let xbefore = xlog.all.count
let xagain = await collect(xonb.run(restore: nil, hub: replaceHub(xlog, replies: [#"{"ok":1}"#], listed: ["new1", "old1"]), hubHost: "10.0.0.2"))
let xnew = Array(xlog.all.dropFirst(xbefore))
check(xagain.error == nil && xagain.steps == [.waitingOnHub, .lettingHubIn, .done], "the second try only waits, then is done (\(xagain.steps))")
check(xnew.contains("hub /api/replace?old=old1&new=new1") && !xnew.contains { $0.hasPrefix("hub /api/net") || $0.hasPrefix("hub /api/backup") || $0.hasPrefix("ble ") },
      "the second try replaces the remembered backup, with no network, backup or Bluetooth command\n  got \(xnew.map { String($0.prefix(60)) })")
// The hub client: a refused replace throws the hub's words; a backups list that cannot be read is not "none"
let rc = HubClient(transport: ScriptedDevice(name: "hub", log: Recorder(), address: "10.0.0.2/hub") { _ in busy })
do { try await rc.replace(old: "a", new: "b"); check(false, "a refused replace throws") }
catch { check(error.localizedDescription == "The hub is updating a controller", "a refused replace: the hub's words (\(error.localizedDescription))") }
let badBackups = HubClient(transport: ScriptedDevice(name: "hub", log: Recorder(), address: "10.0.0.2/hub") { _ in "not json" })
do { _ = try await badBackups.backups(); check(false, "backups that cannot be read throw") } catch { check(true, "backups that cannot be read throw") }
let noBackups = HubClient(transport: ScriptedDevice(name: "hub", log: Recorder(), address: "10.0.0.2/hub") { _ in #"{"ok":1,"b":[]}"# })
check((try? await noBackups.backups())?.isEmpty == true, "no backups: an empty list")

// ---- firmware (Shared/FirmwareInstaller.swift)
final class FakeUploader: FirmwareUploader, @unchecked Sendable {
    let log: Recorder, answers: Cell<[String]>
    init(log: Recorder, answers: [String]) { self.log = log; self.answers = Cell(answers) }
    func upload(_ file: Data, to address: String, timeout: TimeInterval) async throws -> Data {
        log.add("upload \(String(decoding: file, as: UTF8.self)) to \(address)")
        var a = answers.value; let first = a.isEmpty ? #"{"ok":1}"# : a.removeFirst(); answers.value = a
        return Data(first.utf8)
    }
}
/// A controller update through a fake hub: `infos` are the hub's /api/info answers in turn (the last one repeats).
/// `boots` are the controller's boot ids at each look in turn (the last one repeats); nil is a hello that does not answer.
func fakeInstaller(_ log: Recorder, infos: [String], uploads: [String] = [], boots: [String?], hub fresh: (@Sendable () -> HubClient)? = nil) -> FirmwareInstaller {
    let seen = Cell(0), bootsLeft = Cell(boots)
    let hub = HubClient(transport: ScriptedDevice(name: "hub", log: log, address: "10.0.0.2/hub") { c in
        guard cmdPath(c) == HubApi.info else { return #"{"ok":1}"# }
        let i = infos[min(seen.value, infos.count - 1)]; seen.value += 1; return i
    })
    var f = FirmwareInstaller(hub: { fresh?() ?? hub }, uploader: FakeUploader(log: log, answers: uploads), sleep: { _ in }, download: { file, _ in log.add("download \(file)"); return Data(file.utf8) })
    f.look = { host in
        var b = bootsLeft.value; let boot = b.count > 1 ? b.removeFirst() : b[0]; bootsLeft.value = b
        guard let boot else { log.add("look -"); return nil }
        log.add("look \(boot)"); return Hello(id: "den1", name: "Den", fw: boot == "b2" ? "2.3.0" : "2.2.1", boot: boot, img: "aaa", owned: 1, home: nil, net: "thread", hub: 1)
    }
    return f
}
let fwCtrl = { (log: Recorder) in ControllerClient(transport: ScriptedDevice(name: "ctrl", log: log, address: "10.0.0.2/c/den1") { _ in #"{"ok":1}"# }) }
let rel = FirmwareRelease(version: "2.3.0", file: "full.bin", size: 9, sha256: "x", notes: nil,
                              patches: [.init(from: "aaa", file: "patch.bin", size: 1, sha256: "y"), .init(from: "zzz", file: "other.bin", size: 1, sha256: "z")])

// The update fails on the controller: the hub's reason is shown
let elog = Recorder()
let failed = await collect(fakeInstaller(elog, infos: [hubInfoJSON("den1", hubCid: nil, ota: 1, pct: 40), hubInfoJSON("den1", hubCid: nil, ota: 4, err: "the controller stopped answering")],
                                     boots: ["b1"]).install(.file(Data("f.bin".utf8)), on: fwCtrl(elog), id: "den1"))
check(failed.error?.localizedDescription == "The controller stopped answering" && failed.steps == [.sending, .hub(0), .hub(40)], "a failed update shows the hub's reason (\(failed.steps))")
check(elog.all.prefix(3) == ["ctrl /api/otaopen", "hub /api/upload?id=den1", "look b1"] && elog.count("upload f.bin to 10.0.0.2/c/den1/api/update") == 1,
      "allowed on the controller and the hub, then posted to the controller's address on the hub")
check(elog.count("ctrl /api/keep") == 0, "a failed update is never kept")

// The patch is refused: the whole file follows, and it is kept only once the controller restarted (a new boot id)
let plog = Recorder()
let pinst = fakeInstaller(plog, infos: [hubInfoJSON("den1", hubCid: nil, ota: 3)], uploads: [#"{"ok":0,"err":"not a patch for this firmware"}"#], boots: ["b1", "b1", "b1", "b1", "b2"])
let patched = await collect(pinst.install(.release(rel), on: fwCtrl(plog), id: "den1"))
check(patched.error == nil && patched.steps.last == .done("2.3.0"), "the update finishes on the whole file (\(patched.error?.localizedDescription ?? "-"))")
check(plog.all.filter { $0.hasPrefix("download") || $0.hasPrefix("upload") } == ["download patch.bin", "upload patch.bin to 10.0.0.2/c/den1/api/update", "download full.bin", "upload full.bin to 10.0.0.2/c/den1/api/update"],
      "the patch for exactly the running firmware first, then the whole file")
check(patched.steps.prefix(3) == [.downloading, .sending, .downloading], "the steps go back to downloading for the whole file")
let keepAt = plog.all.firstIndex(of: "ctrl /api/keep"), newBootAt = plog.all.firstIndex(of: "look b2")
check(plog.count("ctrl /api/keep") == 1 && keepAt != nil && newBootAt != nil && keepAt! > newBootAt!, "kept once, and only after the boot id changed")
check(patched.steps.suffix(3) == [.restarting, .confirming, .done("2.3.0")], "restart, check it runs, done")

// The first hello does not answer once: it is asked again, and the update is kept only after the boot id changed
let hlog1 = Recorder()
let retried = await collect(fakeInstaller(hlog1, infos: [hubInfoJSON("den1", hubCid: nil, ota: 3)], boots: [nil, "b1", "b1", "b1", "b2"])
    .install(.file(Data("f.bin".utf8)), on: fwCtrl(hlog1), id: "den1"))
let rKeepAt = hlog1.all.firstIndex(of: "ctrl /api/keep"), rNewBootAt = hlog1.all.firstIndex(of: "look b2")
check(retried.error == nil && retried.steps.last == .done("2.3.0"), "a lost first hello is asked again and the update finishes (\(retried.error?.localizedDescription ?? "-"))")
check(hlog1.count("ctrl /api/keep") == 1 && rKeepAt != nil && rNewBootAt != nil && rKeepAt! > rNewBootAt!, "after a lost first hello: kept once, only after the boot id changed")

// The first hello does not answer and the controller never restarts: never kept (issue #109)
let hlog2 = Recorder()
let noRestart = await collect(fakeInstaller(hlog2, infos: [hubInfoJSON("den1", hubCid: nil, ota: 3)], boots: [nil, "b1"])
    .install(.file(Data("f.bin".utf8)), on: fwCtrl(hlog2), id: "den1"))
check(hlog2.count("ctrl /api/keep") == 0, "a controller that never restarted is not kept, also after a lost first hello")
check(noRestart.error?.localizedDescription.hasPrefix("The controller did not come back.") == true, "it says the controller did not come back (\(noRestart.error?.localizedDescription ?? "-"))")

// No hello ever answers: stopped before the upload, nothing sent
let hlog3 = Recorder()
let silent = await collect(fakeInstaller(hlog3, infos: [hubInfoJSON("den1", hubCid: nil, ota: 3)], boots: [nil])
    .install(.file(Data("f.bin".utf8)), on: fwCtrl(hlog3), id: "den1"))
check(silent.error?.localizedDescription == "The controller is not answering. Nothing was sent. Try again in a moment." && silent.steps == [.sending],
      "a controller that never answers the first hello: stopped before the upload (\(silent.error?.localizedDescription ?? "-"))")
check(hlog3.count("upload") == 0 && hlog3.count("ctrl /api/keep") == 0 && hlog3.count("look -") == 5, "nothing posted, nothing kept, five tries")

// The hub gets a new address during an update: each look at its progress asks for the hub's client again
let mlog = Recorder(), clientAsks = Cell(0)
let movedHub = HubClient(transport: ScriptedDevice(name: "hub2", log: mlog, address: "10.0.0.9/hub") { c in
    cmdPath(c) == HubApi.info ? hubInfoJSON("den1", hubCid: nil, ota: 3) : #"{"ok":1}"#
})
let oldHub = HubClient(transport: ScriptedDevice(name: "hub", log: mlog, address: "10.0.0.2/hub") { c in
    cmdPath(c) == HubApi.info ? hubInfoJSON("den1", hubCid: nil, ota: 1, pct: 10) : #"{"ok":1}"#
})
let mrun = await collect(fakeInstaller(mlog, infos: [], boots: ["b1", "b2"], hub: { clientAsks.value += 1; return clientAsks.value <= 2 ? oldHub : movedHub })
    .install(.file(Data("f.bin".utf8)), on: fwCtrl(mlog), id: "den1"))
check(mrun.error == nil && mrun.steps.last == .done("2.3.0") && mlog.count("hub2 /api/info") == 1, "the update follows the hub to its new address (\(mrun.error?.localizedDescription ?? "-"))")

// The hub's own update: allowed, posted to the hub, done once the hub answers with the new version
let ulog = Recorder()
var uinst = fakeInstaller(ulog, infos: [hubInfoJSON("den1", hubCid: nil)], boots: ["b1"])
let hubFw = Cell(["0.3.5", "0.3.5", "0.3.6"])
uinst.look = { host in var v = hubFw.value; let fw = v.count > 1 ? v.removeFirst() : v[0]; hubFw.value = v; ulog.add("look \(host)"); return Hello(id: "hub", name: "Tilt Hub", fw: fw, boot: "h1", img: nil, owned: 1, home: nil, net: nil, hub: nil) }
let hubRelease = FirmwareRelease(version: "0.3.6", file: "hub.bin", size: 1, sha256: "h", notes: nil, patches: nil)
let hubRun = await collect(uinst.updateHub(to: hubRelease, hubHost: "10.0.0.2"))
check(hubRun.error == nil && hubRun.steps == [.downloading, .sending, .restarting, .done], "the hub update steps")
check(ulog.all.prefix(3) == ["download hub.bin", "hub /api/hubupdate", "upload hub.bin to 10.0.0.2/hub/api/update"] && ulog.count("look 10.0.0.2/hub") == 3, "allowed, posted to the hub, then waited for its new version")
let refusedHub = await collect(fakeInstaller(Recorder(), infos: [hubInfoJSON("den1", hubCid: nil)], uploads: [#"{"ok":0}"#], boots: ["b1"]).updateHub(to: hubRelease, hubHost: "10.0.0.2"))
check(refusedHub.error?.localizedDescription == "The Tilt Hub did not take the update.", "a hub that does not take the file says so")
// ---- the Tilt Hub's push alerts: every kind the hub sends has its own words, and the battery lines are the hub's
let hubKinds = ["stall", "silent", "batt-low", "batt-crit", "batt-dead", "update", "hub-update", "test"]
for k in hubKinds + ["hub-offline"] {
    check(AlertWords.title(kind: k, room: "Den", detail: "15") != AlertWords.title(kind: "something-new", room: "Den", detail: ""), "alert \(k) has its own title")
}
check(AlertWords.title(kind: "stall", room: "Den", detail: "Left") == "Den: Left got stuck", "a stall names the blind")
check(AlertWords.body(kind: "batt-low", room: "Den", detail: "15").hasPrefix("The battery is at 15%."), "the battery alert gives the percent")
let pushed = AlertWords.push(["kind": "stall", "name": "Den", "detail": "Left"])
check(pushed?.title == "Den: Left got stuck" && pushed?.body == AlertWords.body(kind: "stall", room: "Den", detail: "Left"), "a push's words from the Alert record's fields")
let pushedBare = AlertWords.push(["kind": "silent"])
check(pushedBare?.title == AlertWords.title(kind: "silent", room: "", detail: ""), "a push with only a kind")
check(AlertWords.push(nil) == nil && AlertWords.push(["name": "Den"]) == nil, "no fields or no kind: iOS shows the push as it came")
let rules = (try? String(contentsOfFile: "../../firmware/tilt_hub/main/alert_rules.h", encoding: .utf8)) ?? ""
check(rules.contains("ALERT_LOW_PCT = \(ControllerState.Battery.lowPercent),") && rules.contains("ALERT_CRIT_PCT = \(ControllerState.Battery.criticalPercent),"), "the hub's battery lines are the app's (alert_rules.h)")
let hubSrc = rules + ["hub_alerts.h", "hub_api.h"].map { (try? String(contentsOfFile: "../../firmware/tilt_hub/main/\($0)", encoding: .utf8)) ?? "" }.joined()
for k in hubKinds { check(hubSrc.contains("\"\(k)\""), "the hub sends alert \(k) (as \"\(k)\" in alert_rules.h, hub_alerts.h or hub_api.h)") }

// ---- blind setup (Shared/BlindSetup.swift)
func blind(hid: Int = 0, pres: Int = 1, seen: Int = 1, cal: Int = 1, mov: Int = 0, q: Int = 0, last: String = "") -> BlindState {
    BlindState(name: "B", hid: hid, pres: pres, seen: seen, cal: cal, tilt: 0, tgt: nil, mov: mov, q: q, fav: 0, ang: nil, last: last)
}
let ts = Date(timeIntervalSince1970: 1_800_000_000)
var su = BlindSetup()
check(!su.steady(at: ts), "no reading yet: not steady")
su.reading(angle: 359.8, at: ts); su.reading(angle: 0.1, at: ts.addingTimeInterval(0.2))
check(su.steady(at: ts.addingTimeInterval(1.5)), "359.8 to 0.1 is noise across 0/360, not a turn")
su.reading(angle: 359.0, at: ts.addingTimeInterval(1.6)); su.reading(angle: 1.0, at: ts.addingTimeInterval(1.7))
check(!su.steady(at: ts.addingTimeInterval(2.5)) && su.steady(at: ts.addingTimeInterval(3.0)), "359 to 1 is a 2 degree turn: wait 1.2 s after it")
su.reading(angle: 10, at: ts.addingTimeInterval(4)); su.reading(angle: 200, at: ts.addingTimeInterval(4.1))
check(!su.steady(at: ts.addingTimeInterval(4.5)), "a big turn is a turn")
su.reading(angle: nil, at: ts.addingTimeInterval(9))
check(!su.steady(at: ts.addingTimeInterval(20)), "the sensor gave nothing: not steady")
let okA = CommandAnswer(ok: 1, err: nil, proof: nil, prob: nil)
check(su.mark == .up && su.marked(okA) == .next(step: 1) && su.mark == .open, "a saved mark: on to the next")
check(su.marked(CommandAnswer(ok: 0, err: "no reading", proof: nil, prob: nil)) == .failed(reason: "No reading") && su.step == 1, "a refused mark: stay, with the reason")
_ = su.marked(okA)
check(su.mark == .down && su.marked(CommandAnswer(ok: 1, err: nil, proof: nil, prob: "up and down are too close")) == .restart(reason: "Up and down are too close. Start again from step 1.") && su.step == 0, "bad marks: start again from step 1")
_ = su.marked(okA); _ = su.marked(okA)
check(su.marked(okA) == .next(step: 3) && su.done && su.mark == nil, "three good marks: done")
su.back(); check(su.step == 2, "back one step")
var wc = BlindSetup.WiringCheck()
check(wc.poll(nil, elapsed: 1) == .wait && wc.poll(blind(last: "reached 0"), elapsed: 1) == .wait, "before the move starts: wait")
check(wc.poll(blind(mov: 1), elapsed: 2) == .wait && wc.poll(blind(last: "reached open"), elapsed: 3) == .reached, "moved, then reached")
var wc2 = BlindSetup.WiringCheck()
check(wc2.poll(blind(last: "already there"), elapsed: 5) == .reached, "already at Open: reached")
check(wc2.poll(blind(last: "blocked: no turn"), elapsed: 6) == .failed(reason: "The blind did not reach Open (blocked: no turn). Check it turns freely, then tap Open."), "did not get there: says why")
check(BlindSetup.WiringCheck.words(sign: -1).contains("other way round") && BlindSetup.WiringCheck.words(sign: 1).contains("right way") && BlindSetup.WiringCheck.words(sign: nil).contains("right way"), "the wiring words")
check(blind(cal: 0).needsSetup && !blind(cal: 1).needsSetup, "not marked: needs setup")
check(!blind(hid: 1, cal: 0).needsSetup && !blind(pres: 0, seen: 1, cal: 0).needsSetup, "hidden or an empty port: no setup asked for")
check(blind(pres: 0, seen: 0, cal: 0).needsSetup, "a port not checked yet still asks for setup")

// ---- scenes (Shared/Scenes.swift) and the motor sign, against scripted controllers
actor Scripted: ControllerTransport {
    let answers: [String: String]
    var sent: [String] = []
    init(_ answers: [String: String]) { self.answers = answers }
    var host: String { "fake" }
    func move(to host: String) {}
    func call(_ command: String) async throws -> Data {
        sent.append(command)
        if let a = answers.first(where: { command.hasPrefix($0.key) })?.value { return Data(a.utf8) }
        throw URLError(.timedOut)
    }
}
let den = Scripted(["/api/go": #"{"ok":1}"#, "/api/dev": #"{"fw":"x","p":[{"ang":1,"sign":1},{"ang":2,"sign":-1}]}"#])
let office = Scripted(["/api/go": #"{"ok":0,"err":"too low to move"}"#])
let scene = BlindScene(name: "Movie", tilts: [BlindTarget(controller: "den", blind: 0): -100, BlindTarget(controller: "den", blind: 1): -100,
                                              BlindTarget(controller: "office", blind: 0): 50, BlindTarget(controller: "gone", blind: 0): 0])
let run = await Scenes.run(scene, clients: ["den": ControllerClient(transport: den), "office": ControllerClient(transport: office)])
check(run.reached == 2 && run.failed == ["office": "Too low to move"], "a scene moves what it can, says why not, and skips a missing controller")
check(Set(await den.sent) == ["/api/go?b=0&t=-100", "/api/go?b=1&t=-100"], "a scene sends each blind its tilt")
let signs = [await ControllerClient(transport: den).motorSign(blind: 0), await ControllerClient(transport: den).motorSign(blind: 1),
             await ControllerClient(transport: den).motorSign(blind: 2), await ControllerClient(transport: office).motorSign(blind: 0)]
check(signs == [1, -1, nil, nil], "the motor sign, typed; nil when there is no such port or no answer")
let onlyDen = BlindScene(name: "Den", tilts: [BlindTarget(controller: "den", blind: 0): 0]), empty0 = BlindScene(name: "Empty")
let pruned = Scenes.prune([scene, onlyDen, empty0], controller: "den")
check(pruned.map(\.name) == ["Movie", "Empty"], "removing a controller removes the scenes that only moved its blinds")
let sd = UserDefaults(suiteName: "tilt-tests-\(UUID())")!
Scenes.save([scene, onlyDen], sd)
check(Scenes.load(sd) == [scene, onlyDen] && Scenes.load(UserDefaults(suiteName: "tilt-tests-empty-\(UUID())")!) == [], "scenes are kept and read back")
check(TiltMath.tilt(percentOpen: 100, closeUp: true) == 0 && TiltMath.tilt(percentOpen: 0, closeUp: true) == 100 && TiltMath.tilt(percentOpen: 0, closeUp: false) == -100, "percent open: 100 is level, 0 is closed on the Close side")
check(TiltMath.tilt(percentOpen: 30, closeUp: false) == -70 && TiltMath.tilt(percentOpen: 130, closeUp: true) == 0, "in between, and out of range is held to 0…100")

// ---- people as shown (Shared/Client.swift People)
let pk = { (cid: String, me: Int, wait: Int?) in PhoneKey(cid: cid, name: cid, owner: 0, me: me, wait: wait, code: nil) }
let shown = People.shown([pk("x", 0, 0), pk("hub", 0, 1), pk("w", 0, 1), pk("me", 1, 0)], hubCid: "hub")
check(shown.map(\.cid) == ["me", "w", "x"], "the hub's own key is left out; this phone first, then requests")
check(People.shown([pk("hub", 0, 1)], hubCid: nil).count == 1, "not on a hub: nobody is left out")

// Recovery progress through the hub: a lost answer or two does not end it, three in a row do.
do {
    var poll = RecoveryPoll()
    check(!poll.missed() && !poll.missed(), "two lost answers: keep watching")
    poll.answered()
    check(!poll.missed() && !poll.missed(), "an answer starts the count again")
    check(poll.missed(), "three in a row: give up")
}

// ---- a request to join a controller (Shared/JoinProgress.swift)
do {
    let rec = { (id: String, code: String?) in ControllerRecord(id: id, name: id, host: "h", cid: "c", owner: false, waiting: code == nil ? nil : true, code: code) }
    let asked = rec("a", "3829")
    check(JoinProgress.of(id: "a", joined: [], waiting: [asked], denied: []) == .waiting(code: "3829"), "asked and not answered: waiting, with the code")
    check(JoinProgress.of(id: "a", joined: [rec("a", nil)], waiting: [], denied: []) == .approved, "an owner approved: in")
    check(JoinProgress.of(id: "a", joined: [], waiting: [asked], denied: ["a"]) == .declined, "an owner declined")
    check(JoinProgress.of(id: "a", joined: [], waiting: [], denied: []) == .gone, "the request was taken back")
    check(JoinProgress.of(id: "a", joined: [rec("b", nil)], waiting: [asked], denied: []) == .waiting(code: "3829"), "another room being in does not hide this request")
    let noCode = ControllerRecord(id: "a", name: "a", host: "h", cid: "c", owner: false, waiting: true, code: nil)
    check(JoinProgress.of(id: "a", joined: [], waiting: [noCode], denied: []) == .waiting(code: ""), "no code saved: waiting with an empty code")
}

// ---- this iPhone's request to join the Tilt Hub (Shared/Store.swift HubRecord, Shared/Secure.swift JoinRequest)
/// Today's HubRecord, with Swift's own Codable: what an older build reads.
struct OldHubRecord: Codable, Equatable {
    var id: String, host: String, cid: String, owner: Bool
    var waiting: Bool = false, code: String? = nil, topic: String? = nil
}
do {
    func obj(_ d: Data) -> NSDictionary? { (try? JSONSerialization.jsonObject(with: d)) as? NSDictionary }
    func decode(_ json: String) -> HubRecord? { try? JSONDecoder().decode(HubRecord.self, from: Data(json.utf8)) }
    func encoded(_ r: HubRecord) -> NSDictionary? { (try? JSONEncoder().encode(r)).flatMap(obj) }
    let inJSON = #"{"id":"h1","host":"10.0.0.5","cid":"0101","owner":true,"waiting":false,"topic":"tp"}"#
    let askJSON = #"{"id":"h1","host":"10.0.0.5","cid":"0101","owner":false,"waiting":true,"code":"3829"}"#
    let noCodeJSON = #"{"id":"h1","host":"10.0.0.5","cid":"0101","owner":false,"waiting":true}"#
    let isIn = decode(inJSON)
    check(isIn?.request == nil && isIn?.id == "h1" && isIn?.host == "10.0.0.5" && isIn?.cid == "0101" && isIn?.owner == true && isIn?.topic == "tp",
          "a saved record of a phone that is in opens as in, with everything as saved")
    check(decode(askJSON)?.request == JoinRequest(code: "3829"), "a saved request with its code opens as waiting, with the code")
    check(decode(noCodeJSON)?.request == JoinRequest(code: ""), "a saved request with no code opens as waiting, with an empty code")
    for j in [inJSON, askJSON, noCodeJSON] {
        check(decode(j).flatMap(encoded) == obj(Data(j.utf8)), "a saved record is written again with exactly its keys and values: \(j)")
    }
    let stray = decode(#"{"id":"h1","host":"h","cid":"c","owner":false,"waiting":false,"code":"3829"}"#)
    check(stray != nil && stray?.request == nil, "waiting false with a code: in")
    check(stray != nil && stray.flatMap(encoded)?["code"] == nil, "and the stray code is not written")
    let noWaiting = decode(#"{"id":"h1","host":"h","cid":"c","owner":false}"#)
    check(noWaiting != nil && noWaiting?.request == nil, "no waiting key: in, not an error")
    let fresh = [HubRecord(id: "h", host: "a", cid: "c", owner: true, topic: "t"),
                 HubRecord(id: "h", host: "a", cid: "c", owner: false, request: JoinRequest(code: "0042"))]
    for r in fresh {
        let what = r.request == nil ? "in" : "waiting"
        let back = (try? JSONEncoder().encode(r)).flatMap { try? JSONDecoder().decode(HubRecord.self, from: $0) }
        check(back == r, "a new record goes out and back unchanged (\(what))")
        let old = (try? JSONEncoder().encode(r)).flatMap { try? JSONDecoder().decode(OldHubRecord.self, from: $0) }
        check(old != nil && old?.waiting == (r.request != nil) && (old?.code ?? "") == (r.request?.code ?? "") && old?.topic == r.topic,
              "an older build opens a new record the same (\(what))")
    }
    check(paired.request == JoinRequest(code: "1585"), "a phone that asked: its request carries the join code")
    check(Paired(cid: Data(repeating: 1, count: 8), key: key, owner: true).request == nil, "an owner has no request")
}

// ---- the controller poll rules (Shared/ControllerPoll.swift): what the app does with each answer from a controller
do {
    typealias P = ControllerPoll
    let batt = ControllerState.Battery(v: 3.9, pct: 80, st: "battery", low: 0)
    func pollState(mv: Int = -1, asks: Int? = nil, hkey: Int? = 1, me: Int? = 1, topic: String? = "t1") -> ControllerState {
        ControllerState(v: "2.2.1", name: "Den", batt: batt, closeUp: 1, sync: 0, mv: mv, hk: nil, asks: asks, hkey: hkey,
                        me: me, gentle: nil, topic: topic, b: [])
    }
    let home = ControllerRecord(id: "aa", name: "Den", host: "192.168.1.5", cid: "c1", owner: true, waiting: nil, code: nil, topic: "t1")
    var hubbed = home; hubbed.host = "hub.local/c/aa"
    func poll(_ a: P.Answer, _ r: ControllerRecord, memory: P.Memory = P.Memory(), asked: Int = 0, moving: Bool = false, boost: Bool = false) -> P.Outcome {
        P.reconcile(a, record: r, memory: memory, asked: asked, moving: moving, boost: boost)
    }
    func saves(_ o: P.Outcome) -> Int { o.effects.filter { $0 == .saveRecord }.count }

    // 1. a plain answer for an Owner, nothing new
    let plain = poll(.state(pollState()), hubbed)
    check(plain.online == true && plain.answered && plain.record == hubbed, "a plain answer: online, answered, record as it was")
    check(plain.effects == [.watch(topic: "t1")], "a plain answer for an Owner: only the watch (got \(plain.effects))")
    check(plain.next == .after(.milliseconds(1200)), "a plain answer: ask again in 1200 ms")
    // a slow answer during a pull (#301): two good answers, then one miss, and the room is not Unreachable
    let good2 = poll(.state(pollState()), hubbed, memory: poll(.state(pollState()), hubbed).memory)
    let slow = poll(.failed, hubbed, memory: good2.memory)
    check(slow.online == nil && slow.memory.misses == 1, "one miss after good answers leaves online alone: a pull never marks a room Unreachable")

    // 2. a Join request that was waiting is answered
    var asking = hubbed; asking.waiting = true; asking.code = "1585"
    let let_in = poll(.state(pollState()), asking)
    check(let_in.record.waiting == nil && let_in.record.code == nil, "let in: no longer waiting, the code is gone")
    check(saves(let_in) == 1 && let_in.effects.contains(.clearJoin(cid: "c1")), "let in: saved once, the iCloud note taken away")

    // 3. a new topic
    let newTopic = poll(.state(pollState(topic: "t2")), hubbed)
    check(newTopic.record.topic == "t2" && saves(newTopic) == 1 && newTopic.effects.contains(.watch(topic: "t2")), "a new topic is kept, saved and watched")
    check(saves(poll(.state(pollState(topic: "")), hubbed)) == 0 && poll(.state(pollState(topic: "")), hubbed).record.topic == "t1", "an empty topic changes nothing")
    check(saves(poll(.state(pollState(topic: "t1")), hubbed)) == 0, "the same topic changes nothing")

    // 4. the role follows the controller, before watch / unwatch
    let madeGuest = poll(.state(pollState(me: 0)), hubbed)
    check(!madeGuest.record.owner && saves(madeGuest) == 1, "me 0 on an Owner record: now a Guest, saved")
    check(madeGuest.effects.contains(.unwatch(topic: "t1")) && !madeGuest.effects.contains(.watch(topic: "t1")), "a new Guest is unwatched on this ask")
    var guest = hubbed; guest.owner = false
    let madeOwner = poll(.state(pollState(me: 1)), guest)
    check(madeOwner.record.owner && madeOwner.effects.contains(.watch(topic: "t1")), "me 1 on a Guest record: now an Owner, watched")
    check(poll(.state(pollState(me: nil)), guest).record.owner == false && poll(.state(pollState(me: nil)), hubbed).record.owner, "no me (older firmware): the role stays")

    // 5. three healings at once: one save
    let all3 = poll(.state(pollState(me: 0, topic: "t2")), asking)
    check(saves(all3) == 1 && all3.record.waiting == nil && all3.record.topic == "t2" && !all3.record.owner, "three healings, one save")

    // 6. Join requests to load
    check(poll(.state(pollState(asks: 2)), hubbed, asked: 0).effects.contains(.loadRequests), "new Join requests: load them")
    check(!poll(.state(pollState(asks: 2)), hubbed, asked: 2).effects.contains(.loadRequests), "the same count: no load")
    check(!poll(.state(pollState(asks: 2, me: 0)), guest, asked: 0).effects.contains(.loadRequests), "a Guest never loads them")

    // 7. tell the controller the hub's key, once
    let tell = poll(.state(pollState(hkey: 0)), hubbed)
    check(tell.effects.contains(.admitHub) && tell.memory.hubKeyTold, "Owner on a hub, hkey 0: tell it the hub's key")
    check(!poll(.state(pollState(hkey: 0)), hubbed, memory: tell.memory).effects.contains(.admitHub), "told once: not again")
    check(!poll(.state(pollState(hkey: 0)), home).effects.contains(.admitHub), "not on a hub: no hub key")
    check(!poll(.state(pollState(hkey: 0, me: 0)), guest).effects.contains(.admitHub), "a Guest: no hub key")
    check(!poll(.state(pollState(hkey: 1)), hubbed).effects.contains(.admitHub), "hkey 1: already knows")

    // 8. the battery: the phone judges it only off a hub
    check(poll(.state(pollState()), home).effects.contains(.batteryNotice(name: "Den", reading: batt.reading)), "not on a hub: the phone checks the battery")
    check(!poll(.state(pollState()), hubbed).effects.contains { if case .batteryNotice = $0 { true } else { false } }, "on a hub: the hub's alerts")

    // 9. pace
    check(poll(.state(pollState(mv: 0)), hubbed).next == .after(.milliseconds(350)), "a move under way: 350 ms")
    check(poll(.state(pollState()), hubbed, boost: true).next == .after(.milliseconds(350)), "boost: 350 ms")
    check(poll(.state(pollState()), hubbed, moving: true).next == .after(.milliseconds(1200)), "a state with no move: its own mv wins, 1200 ms")

    // 10. misses
    var m = P.Memory(), onlines: [Bool?] = []
    for _ in 0..<3 { let o = poll(.failed, hubbed, memory: m); m = o.memory; onlines.append(o.online) }
    check(onlines == [nil, nil, false] && m.misses == 3, "Unreachable from the third miss in a row (got \(onlines))")
    let back = poll(.state(pollState()), hubbed, memory: m)
    check(back.memory.misses == 0 && back.online == true, "an answer after misses: online, misses reset")
    check(poll(.failed, hubbed, moving: true).next == .after(.milliseconds(350)) && poll(.failed, hubbed).next == .after(.milliseconds(1200)), "a miss: the usual gap")
    check(!poll(.failed, hubbed).answered && poll(.failed, hubbed).effects.isEmpty, "a miss: no answer, no effects")

    // 11. waiting for an Owner
    let wait = poll(.waiting, asking, memory: P.Memory(misses: 2, hubKeyTold: false))
    check(wait.online == true && wait.memory.misses == 2 && wait.effects.isEmpty && wait.record == asking && !wait.answered, "waiting: online, nothing else")
    check(wait.next == .after(.milliseconds(3200)), "waiting: 2 s more than the usual gap")

    // 12. not paired
    let no = poll(.notPaired, asking)
    check(no.next == .denied && no.effects.isEmpty, "not paired while waiting: turned down")
    check(poll(.notPaired, hubbed).next == .removed, "not paired once in: removed")

    // 13. a display name that did not reach it is sent on the first good poll
    check(P.reconcile(.state(pollState()), record: hubbed, memory: P.Memory(), asked: 0, moving: false, boost: false, nameOwed: true).effects.contains(.tellName),
          "a name owed and a good poll: tell it the name")
    check(!poll(.state(pollState()), hubbed).effects.contains(.tellName), "no name owed: nothing to tell")
    check(!P.reconcile(.failed, record: hubbed, memory: P.Memory(), asked: 0, moving: false, boost: false, nameOwed: true).effects.contains(.tellName),
          "a missed poll: not now")
}

// ---- Pairing (Shared/Secure.swift), against a fake controller side: no network
/// A controller's half of Pairing, as firmware sec.h does it: its own key pair, the Pairing key from the shared secret
/// (salted with the Setup code, if any), and the check made with the key without the Setup code.
final class PairingSide: @unchecked Sendable {
    let me = P256.KeyAgreement.PrivateKey(), salt: Data, extra: [String: Any], badCheck: Bool
    var key = Data(), plainKey = Data(), asked: [String: String] = [:]
    init(salt: Data = Data(), extra: [String: Any] = [:], badCheck: Bool = false) { self.salt = salt; self.extra = extra; self.badCheck = badCheck }
    func answer(_ body: Data) -> (Int, Data) {
        asked = (try? JSONSerialization.jsonObject(with: body)) as? [String: String] ?? [:]
        let phone = Data(base64Encoded: asked["pub"] ?? "") ?? Data()
        let shared = try! me.sharedSecretFromKeyAgreement(with: P256.KeyAgreement.PublicKey(x963Representation: phone)).withUnsafeBytes { Data($0) }
        let info = Data("blinds-v1".utf8) + phone + me.publicKey.x963Representation
        let salted = HKDF<SHA256>.deriveKey(inputKeyMaterial: SymmetricKey(data: shared), salt: salt, info: info, outputByteCount: 32)
        let plain = HKDF<SHA256>.deriveKey(inputKeyMaterial: SymmetricKey(data: shared), info: info, outputByteCount: 32)
        key = salted.withUnsafeBytes { Data($0) }; plainKey = plain.withUnsafeBytes { Data($0) }
        let check = Data(HMAC<SHA256>.authenticationCode(for: Data("confirm".utf8), using: plain)).prefix(8).hex
        var out: [String: Any] = ["pub": me.publicKey.x963Representation.base64EncodedString(), "cid": "0102030405060708", "check": badCheck ? "0000000000000000" : check]
        out.merge(extra) { $1 }
        return (200, try! JSONSerialization.data(withJSONObject: out))
    }
}
func bytes(_ k: SymmetricKey) -> Data { k.withUnsafeBytes { Data($0) } }
func thrown(_ what: () async throws -> Any) async -> String? {
    do { _ = try await what(); return nil } catch { return error.localizedDescription }
}

let guestSide = PairingSide(extra: ["owner": 0, "wait": 1, "topic": "tp", "blindName": "Left"])
let guestPair = try await Secure.pair(phoneName: "Sam") { guestSide.answer($0) }
check(bytes(guestPair.key) == guestSide.key && guestPair.cid.hex == "0102030405060708", "Pairing: the phone has the key the controller worked out")
check(!guestPair.owner && guestPair.waiting && guestPair.topic == "tp" && guestPair.blindName == "Left" && guestSide.asked["name"] == "Sam", "Pairing: owner, waiting, topic and blindName as answered, the phone's name sent")
let ownerSide = PairingSide(extra: ["owner": 1])
let ownerPair = try await Secure.pair(phoneName: "Alex") { ownerSide.answer($0) }
check(ownerPair.owner && !ownerPair.waiting && ownerPair.topic == "" && ownerPair.blindName == "", "Pairing: an Owner, nothing else said")
let codeSide = PairingSide(salt: Data("12345678".utf8))
let codePair = try await Secure.pair(phoneName: "Alex", salt: Data("12345678".utf8)) { codeSide.answer($0) }
check(bytes(codePair.key) == codeSide.key && codeSide.key != codeSide.plainKey, "Pairing with a Setup code: the salted key, not the plain one, and the check still passes")
check(await thrown { try await Secure.pair(phoneName: "Alex") { PairingSide(badCheck: true).answer($0) } } == "The controller's key did not match. Pairing was cancelled.", "a wrong check cancels Pairing")
check(await thrown { try await Secure.pair(phoneName: "Alex") { _ in (403, Data(#"{"err":"only an owner can add phones"}"#.utf8)) } } == "only an owner can add phones", "a refusal: the controller's reason")
check(await thrown { try await Secure.pair(phoneName: "Alex") { _ in (500, Data()) } } == "Pairing was refused.", "a status that is not 200 and no reason: Pairing was refused")
check(await thrown { try await Secure.pair(phoneName: "Alex") { _ in (200, Data(#"{"err":"busy"}"#.utf8)) } } == "busy", "200 without a key: the controller's reason")
for how in [Secure.Joining.first, .ask, .recover] {
    let side = PairingSide(), sent = Cell<[String]>([])
    _ = try await Secure.pair(host: "10.0.0.5", phoneName: "Sam", how: how) { host, path, body in sent.value.append("\(host)\(path)"); return side.answer(body ?? Data()) }
    check(sent.value == ["10.0.0.5" + how.rawValue], "Pairing \(how) posts to \(how.rawValue)")
}
check(Secure.Joining.first.rawValue == "/x/pair" && Secure.Joining.ask.rawValue == "/x/ask" && Secure.Joining.recover.rawValue == "/x/recover", "the three ways in")

// hello and recovery: the controller's hello is the shared fixture (wire/hello.json, made by its builder in wire.h)
let helloData = try Data(contentsOf: wireDir.appendingPathComponent("hello.json"))
let gotHello = try await Secure.hello("h") { host, path, body in (host == "h" && path == "/x/hello" && body == nil ? 200 : 500, helloData) }
check(gotHello.id == "6055f9aabb0c" && gotHello.name == "Den \"Caf\u{E9}\"" && gotHello.fw == "2.3.0" && gotHello.boot == "a1b2c3d4" && gotHello.owned == 1,
      "a controller's hello decodes (wire/hello.json)")
check(gotHello.img == "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f" && gotHello.home == 0 && gotHello.net == "thread" && gotHello.hub == 1,
      "its firmware image, home, net and hub")
check(await thrown { try await Secure.hello("h") { _, _, _ in (404, helloData) } } == "That is not a Tilt controller.", "a 404 hello: not a Tilt controller")
check(await thrown { try await Secure.hello("h") { _, _, _ in (200, Data("<html>".utf8)) } } == "That is not a Tilt controller.", "a hello that is not JSON: not a Tilt controller")
let recSent = Cell<[String]>([])
let recOn = try await Secure.recovery("h") { _, path, _ in recSent.value.append(path); return (200, Data(#"{"on":1,"step":2,"left":40}"#.utf8)) }
check(recOn?.step == 2 && recOn?.left == 40 && recSent.value == ["/x/recstate"], "a recovery under way: its step and seconds left")
check(try await Secure.recovery("h") { _, _, _ in (200, Data(#"{"on":0,"step":0,"left":0}"#.utf8)) } == nil, "no recovery running: nil")
check(await thrown { try await Secure.recovery("h") { _, _, _ in (504, Data()) } } == "No answer about the recovery.", "no answer about the recovery throws")

// Secure.http and HTTPUploader on a stub session: the request as sent, no network
final class StubHTTP: URLProtocol {
    nonisolated(unsafe) static var seen: [(method: String, url: String, type: String?, body: Data)] = []
    nonisolated(unsafe) static var status = 200
    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }
    override func startLoading() {
        var body = request.httpBody ?? Data()
        if body.isEmpty, let s = request.httpBodyStream {
            s.open(); var buf = [UInt8](repeating: 0, count: 4096)
            while case let n = s.read(&buf, maxLength: buf.count), n > 0 { body.append(buf, count: n) }
            s.close()
        }
        Self.seen.append((request.httpMethod ?? "", request.url?.absoluteString ?? "", request.value(forHTTPHeaderField: "Content-Type"), body))
        client?.urlProtocol(self, didReceive: HTTPURLResponse(url: request.url!, statusCode: Self.status, httpVersion: nil, headerFields: nil)!, cacheStoragePolicy: .notAllowed)
        client?.urlProtocol(self, didLoad: Data("answer".utf8))
        client?.urlProtocolDidFinishLoading(self)
    }
    override func stopLoading() {}
}
let stubSession = URLSession(configuration: { let c = URLSessionConfiguration.ephemeral; c.protocolClasses = [StubHTTP.self]; return c }())
let (getSt, getD) = try await Secure.http("10.0.0.5", "/x/hello", session: stubSession)
check(getSt == 200 && getD == Data("answer".utf8) && StubHTTP.seen.last?.method == "GET" && StubHTTP.seen.last?.url == "http://10.0.0.5/x/hello" && StubHTTP.seen.last?.body.isEmpty == true, "http: a GET with no body")
StubHTTP.status = 409
let (postSt, _) = try await Secure.http("10.0.0.5", "/x", body: Data([1, 2, 3]), session: stubSession)
check(postSt == 409 && StubHTTP.seen.last?.method == "POST" && StubHTTP.seen.last?.body == Data([1, 2, 3]) && StubHTTP.seen.last?.type == "application/octet-stream", "http: a POST with the body as octets, the status passed back")
StubHTTP.status = 200
check(await thrown { try await Secure.hello("[") } == "That address is not valid.", "an address that is not a URL (the real way, no network)")
let upAnswer = try await HTTPUploader(session: stubSession).upload(Data("firmware".utf8), to: "10.0.0.2/hub/api/update", timeout: 5)
check(upAnswer == Data("answer".utf8) && StubHTTP.seen.last?.method == "POST" && StubHTTP.seen.last?.url == "http://10.0.0.2/hub/api/update" && StubHTTP.seen.last?.body == Data("firmware".utf8) && StubHTTP.seen.last?.type == "application/octet-stream", "an upload posts the file and returns the answer")
check(await thrown { try await HTTPUploader(session: stubSession).upload(Data(), to: "[", timeout: 5) } == "The address is not valid.", "an upload to a bad address throws")
check(HTTPUploader().session === URLSession.shared, "the app's uploads go on the shared session")

// ---- the secured link (Shared/Secure.swift Link), against a fake controller that opens and seals like sec.h
final class SealedSide: @unchecked Sendable {
    private let lock = NSLock()
    private var statuses: [Int], boots: [String]
    private(set) var log: [String] = []
    init(statuses: [Int] = [], boots: [String] = ["a1b2c3d4"]) { self.statuses = statuses; self.boots = boots }
    func send(_ host: String, _ path: String, _ body: Data?) -> (Int, Data) {
        lock.lock(); defer { lock.unlock() }
        if path == "/x/hello" {
            let boot = boots.count > 1 ? boots.removeFirst() : boots[0]
            log.append("\(host) hello")
            return (200, Data(#"{"id":"aa11","name":"Den","fw":"2.3.0","boot":"\#(boot)","owned":1}"#.utf8))
        }
        let p = Data(body ?? Data()), cid = p.prefix(8), nonce = p.dropFirst(8).prefix(12)
        let box = try! AES.GCM.SealedBox(nonce: AES.GCM.Nonce(data: nonce), ciphertext: p.dropFirst(20).dropLast(16), tag: p.suffix(16))
        let command = String(decoding: try! AES.GCM.open(box, using: fkey, authenticating: Data("blinds-v1".utf8) + cid), as: UTF8.self)
        log.append("\(host) \(command) @\(Data(nonce.prefix(4)).hex)")
        let st = statuses.isEmpty ? 200 : statuses.removeFirst()
        guard st == 200 else { return (st, Data()) }
        let rn = AES.GCM.Nonce()
        let reply = try! AES.GCM.seal(Data(#"{"ok":1,"did":"\#(command)"}"#.utf8), using: fkey, nonce: rn, authenticating: Data("blinds-v1r".utf8) + cid + nonce)
        return (200, Data(rn) + reply.ciphertext + reply.tag)
    }
}
func linkTo(_ side: SealedSide) -> Link { Link(host: "h1", cid: fcid, key: fkey, send: { side.send($0, $1, $2) }) }
let side1 = SealedSide(), link1 = linkTo(side1)
let reply1 = try await link1.call("/api/s")
_ = try await link1.call("/api/cfg")
check(String(decoding: reply1, as: UTF8.self) == #"{"ok":1,"did":"/api/s"}"#, "Link: the command is sealed and the reply opened")
check(side1.log == ["h1 hello", "h1 /api/s @a1b2c3d4", "h1 /api/cfg @a1b2c3d4"], "Link: hello asked once for the boot id (\(side1.log))")
let side409 = SealedSide(statuses: [409], boots: ["a1b2c3d4", "0a0b0c0d"])
_ = try await linkTo(side409).call("/api/s")
check(side409.log == ["h1 hello", "h1 /api/s @a1b2c3d4", "h1 hello", "h1 /api/s @0a0b0c0d"], "Link: on 409 it asks hello again and sends with the new boot id (\(side409.log))")
check(await thrown { try await linkTo(SealedSide(statuses: [409, 409])).call("/api/s") } == "The controller refused the command.", "Link: 409 twice is refused")
check(await thrown { try await linkTo(SealedSide(statuses: [500])).call("/api/s") } == "The controller refused the command.", "Link: another status is refused")
for (st, problem) in [(401, LinkProblem.notPaired), (410, .notPaired), (403, .waiting)] {
    do { _ = try await linkTo(SealedSide(statuses: [st])).call("/api/s"); check(false, "Link: \(st) throws") }
    catch { check((error as? LinkProblem) == problem, "Link: \(st) is \(problem)") }
}
check(await thrown { try await linkTo(SealedSide(boots: ["a1b2"])).call("/api/s") } == "The controller gave a bad answer.", "Link: a boot id that is not 4 bytes")
check(await thrown { try await linkTo(SealedSide(boots: ["zz"])).call("/api/s") } == "The controller gave a bad answer.", "Link: a boot id that is not hex")
let sideMove = SealedSide(), linkMove = linkTo(sideMove)
_ = try await linkMove.call("/api/s")
await linkMove.move(to: "h1"); _ = try await linkMove.call("/api/s")
await linkMove.move(to: "h2"); _ = try await linkMove.call("/api/s")
let movedHost = await linkMove.host
check(sideMove.log.filter { $0.hasSuffix("hello") } == ["h1 hello", "h2 hello"] && sideMove.log.last == "h2 /api/s @a1b2c3d4" && movedHost == "h2","Link: a new address asks hello again; the same one does not")
check(LinkProblem.waiting.localizedDescription == "Waiting for an owner to let this phone in." && LinkProblem.notPaired.localizedDescription == "This phone is no longer paired with the controller.", "the two link problems' words")

// ---- the controller list and the Siri / widget actions (Shared/Store.swift), on an in-memory Keychain
// (the system Keychain is never called here: an unsigned program could stop on a prompt)
let batt0 = ControllerState.Battery(v: 3.9, pct: 80, st: "battery", low: 0)
func blindAt(_ t: Double) -> BlindState { BlindState(name: "B", hid: 0, pres: 1, seen: 1, cal: 1, tilt: t, tgt: nil, mov: 0, q: 0, fav: 0, ang: nil, last: "") }
Keychain.store = MemoryKeychain.self
let widgetReloads = Cell(0)
TiltActions.reloadWidgets = { widgetReloads.value += 1 }
UserDefaults.standard.removeObject(forKey: Prefs.controllers)
check(TiltActions.records().isEmpty, "nothing published and nothing saved: no controllers")
let demoRecord = ControllerRecord(id: Demo.id, name: "Living Room (Demo)", host: Demo.host, cid: "00", owner: true, waiting: nil, code: nil)
UserDefaults.standard.set(try JSONEncoder().encode([demoRecord]), forKey: Prefs.controllers)
check(TiltActions.records() == [demoRecord], "nothing published: the list the app saved in its settings")
UserDefaults.standard.removeObject(forKey: Prefs.controllers)
check(await thrown { try await TiltActions.all { try await $0.goAll(to: "open") } } == "Tilt could not reach your blinds. Is this iPhone on your home Wi-Fi?", "no controller: it says so")
check(widgetReloads.value == 0, "no controller reached: the widget is not reloaded")
let askingRecord = ControllerRecord(id: "w1", name: "Hall", host: "10.0.0.8", cid: "01", owner: false, waiting: true, code: "1234")
let keylessRecord = ControllerRecord(id: "k1", name: "Office", host: "10.0.0.9", cid: "02", owner: true, waiting: nil, code: nil)
TiltActions.publish([demoRecord, askingRecord, keylessRecord])
Keychain.save(Demo.id, Data(repeating: 7, count: 32)); Keychain.save("w1", Data(repeating: 8, count: 32))
check(TiltActions.records() == [demoRecord, askingRecord, keylessRecord], "a published list reads back the same")
check(TiltActions.clients().map(\.0.id) == [Demo.id], "clients: not one waiting for an Owner, not one with no key")
try await TiltActions.all { try await $0.stop() }
check(widgetReloads.value == 1, "the demo room reached: the widget is reloaded once")
_ = try await OpenBlindsIntent().perform()
check(try await demo.state().b.allSatisfy { $0.tgt == 0 }, "Open Blinds: the demo room's blinds go to 0")
_ = try await CloseBlindsIntent().perform()
check(try await demo.state().b.allSatisfy { $0.tgt == 100 }, "Close Blinds: the demo room's blinds go to closed")
Keychain.delete("w1")
check(Keychain.load("w1") == nil && Keychain.load(Demo.id) == Data(repeating: 7, count: 32), "a deleted key is gone, the others stay")
check(demoRecord.onHub == false && ControllerRecord(id: "a", name: "a", host: "10.0.0.2/c/a1", cid: "", owner: true, waiting: nil, code: nil).onHub, "on a hub: the address is <hub>/c/<id>")
check(blind(mov: 0, q: 0, last: "blocked: no turn").stuck && !blind(mov: 1, last: "blocked: no turn").stuck && !blind(q: 1, last: "blocked: no turn").stuck && !blind(last: "reached open").stuck, "stuck: the last move was blocked, and it is not moving or waiting its turn")
let wordsState = ControllerState(v: "2.3.0", name: "Den", batt: batt0, closeUp: 1, sync: 0, mv: -1, hk: nil, asks: nil, hkey: nil, me: nil, gentle: nil, topic: nil, b: [blindAt(100), blindAt(96)])
check(TiltActions.words(wordsState) == "Closed", "the widget's line for a room")

// ---- the widget (Shared/WidgetRooms.swift): each room's line, and when it looks again
let wDemoState = try await ControllerClient(transport: Demo()).state()
let wTilts = wDemoState.b.compactMap(\.tilt)
let wEntry = await WidgetRooms.load([(demoRecord, ControllerClient(transport: Demo())), (keylessRecord, ControllerClient(transport: DeadHub()))],
                                    now: Date(timeIntervalSince1970: 5))
check(wEntry.paired && wEntry.date == Date(timeIntervalSince1970: 5), "the widget: paired, at the time asked")
check(wEntry.rooms.map(\.name) == ["Living Room (Demo)", "Office"], "the widget: one line per controller, in order")
check(wEntry.rooms[0].status == TiltActions.words(wDemoState) && abs(wEntry.rooms[0].closed - wTilts.map(abs).reduce(0, +) / Double(wTilts.count) / 100) < 1e-9,
      "the widget: a room's words, and how closed it is (the average tilt)")
check(wEntry.rooms[1] == RoomLine(name: "Office", status: "Not reachable", closed: 0), "the widget: a room that does not answer, under its saved name")
check(!wEntry.moving && wEntry.refresh == 900, "the widget: nothing moving, it looks again in 15 minutes")
let wNone = await WidgetRooms.load([])
check(!wNone.paired && wNone.rooms.isEmpty, "the widget: no controller, so it asks to open Tilt")
let wUnready = BlindState(name: "B", hid: 0, pres: 1, seen: 1, cal: 0, tilt: 80, tgt: nil, mov: 0, q: 0, fav: 0, ang: nil, last: "")
let wLine = WidgetRooms.line(ControllerState(v: "2.3.0", name: "Den", batt: batt0, closeUp: 1, sync: 0, mv: -1, hk: nil, asks: nil, hkey: nil, me: nil, gentle: nil, topic: nil,
                                             b: [blindAt(-100), blindAt(50), wUnready]))
check(wLine.name == "Den" && wLine.closed == 0.75, "the widget: closed down counts as closed up, and a blind not set up is left out")
check(WidgetRooms.line(ControllerState(v: "2.3.0", name: "Den", batt: batt0, closeUp: 1, sync: 0, mv: -1, hk: nil, asks: nil, hkey: nil, me: nil, gentle: nil, topic: nil, b: [wUnready])).closed == 0,
      "the widget: no blind ready, open")
let wMoving = TiltEntry(date: .now, rooms: [RoomLine(name: "A", status: "Open", closed: 0), RoomLine(name: "B", status: "Moving", closed: 0), RoomLine(name: "C", status: "Open", closed: 0)], paired: true)
check(wMoving.moving && wMoving.refresh == 20, "the widget: a blind moving, it looks again in 20 seconds")
check(wMoving.shown(small: true).map(\.name) == ["A"] && wMoving.shown(small: false).map(\.name) == ["A", "B"], "the widget: one room on the small one, two on the medium one")
let wSample = TiltEntry.placeholder(at: Date(timeIntervalSince1970: 9))
check(wSample.paired && wSample.date == Date(timeIntervalSince1970: 9) && wSample.rooms == [RoomLine(name: "Living Room", status: "Open", closed: 0)], "the widget gallery's sample")

// ---- the rest of the controller commands (Shared/Client.swift), against a scripted controller
let clog = Recorder()
let cdev = ControllerClient(transport: ScriptedDevice(name: "c", log: clog, address: "10.0.0.7") { c in
    switch cmdPath(c) {
    case Api.config: String(decoding: cfgData, as: UTF8.self)
    case Api.homeOpen: #"{"ok":1,"code":"34970112332","qr":"MT:X"}"#
    case Api.dev: #"{"fw":"2.3.0","p":[]}"#
    case Api.log: #"{"seq":3,"lines":["started","moved"]}"#
    case Api.scenes: #"{"ok":0,"err":"busy"}"#
    default: #"{"ok":1}"#
    }
})
func sentTo(_ what: (ControllerClient) async throws -> Void) async -> String? { try? await what(cdev); return clog.all.last.map { String($0.dropFirst(2)) } }
let cdevName = try await cdev.config().name
check(await sentTo { _ = try await $0.config() } == "/api/cfg" && cdevName == wcfg.name, "config")
check(await sentTo { _ = try await $0.schedules() } == "/api/cfg", "Schedules")
check(await sentTo { try await $0.go(blind: 1, to: "fav") } == "/api/go?b=1&to=fav", "one blind by word")
check(await sentTo { try await $0.goAll(to: "close", gently: 5) } == "/api/go?b=all&to=close&ramp=5", "all, gently")
check(await sentTo { try await $0.goAll(to: "open") } == "/api/go?b=all&to=open", "all, not gently")
check(await sentTo { try await $0.stop() } == "/api/stop", "stop")
check(await sentTo { await $0.jog(blind: 0, dir: -1, percent: 30) } == "/api/jog?b=0&d=-1&p=30&ms=450", "jog")
check(await sentTo { try await $0.restart() } == "/api/reboot", "restart")
check(await sentTo { await $0.watch(blind: 2) } == "/api/watch?b=2", "watch a blind's sensor")
check(await sentTo { _ = try await $0.mark(blind: 1, "up") } == "/api/mark?b=1&w=up", "mark")
check(await sentTo { try await $0.revokeAll() } == "/api/revoke?cid=all", "remove everyone")
check(await sentTo { try await $0.makeOwner(cid: "bb", true) } == "/api/makeowner?cid=bb&on=1", "make an Owner")
check(await sentTo { try await $0.rename(cid: "bb", to: "Sam") } == "/api/keyname?cid=bb&name=Sam", "rename a phone")
check(await sentTo { await $0.leave() } == "/api/leave", "take back a Join request")
check(await sentTo { _ = try await $0.homeSetupCode() } == "/api/homeopen", "Apple Home's code")
let homeOpen = try await cdev.homeSetupCode()
check(homeOpen.code == "34970112332" && homeOpen.qr == "MT:X", "Apple Home's code decodes")
let cdevInfo = await cdev.developerInfo(), cdevLog = await cdev.log()
check(cdevInfo["fw"] as? String == "2.3.0" && cdevLog == ["started", "moved"], "the developer info and the event log decode")
let silentCtrl = ControllerClient(transport: Scripted([:]))
let silentInfo = await silentCtrl.developerInfo(), silentLog = await silentCtrl.log()
check(silentInfo.isEmpty && silentLog.isEmpty, "no answer: empty developer info and log")
check(await thrown { try await cdev.scenes() } == "That did not work.", "a Scenes answer that is neither a list nor unknown command")
check(ppl[0].id == "aa", "a phone's id is its cid")
let linkHost = await ControllerClient.make(record: keylessRecord, key: SymmetricKey(size: .bits256)).transport.host
let demoHost = await ControllerClient.make(record: demoRecord, key: SymmetricKey(size: .bits256)).transport.host
check(linkHost == "10.0.0.9" && demoHost == Demo.host, "a saved controller gets the secured link, the demo room the demo")
check(Prefs.lastSeen("aa") == "seen.aa", "when a controller was last seen, by its id")
check(!developerBuild, "a build made without DEBUG (these tests) is no developer build")

// ---- the rest of the Tilt Hub commands (Shared/HubClient.swift)
let hlog2b = Recorder(), hubHome = Cell(#"{"ok":1,"code":"34970112332","qr":"MT:Y","home":1}"#), hubBackups = Cell(#"{"ok":1,"b":[{"id":"a1","name":"Den","when":5}]}"#)
let hc2 = HubClient(transport: ScriptedDevice(name: "hub", log: hlog2b, address: "10.0.0.2/hub") { c in
    switch cmdPath(c) {
    case HubApi.homeCode: hubHome.value
    case HubApi.backups: hubBackups.value
    default: #"{"ok":1}"#
    }
})
try await hc2.makeOwner(cid: "bb", false); try await hc2.rename(to: "Sam"); try await hc2.leave(); await hc2.takeBackRequest(); try await hc2.resetPeople()
check(hlog2b.all == ["hub /api/makeowner?cid=bb&on=0", "hub /api/keyname?name=Sam", "hub /api/leave", "hub /api/leave", "hub /api/resetpeople"], "hub people commands (\(hlog2b.all))")
let hubBk = try await hc2.backups()
check(hubBk.map(\.id) == ["a1"] && hubBk[0].name == "Den" && hlog2b.all.last == "hub /api/backups", "the hub's backups")
hubBackups.value = #"{"ok":0,"err":"busy"}"#
check(await thrown { try await hc2.backups() } == "Busy", "the hub cannot say: that is not \"no backups\"")
let withHome = try await hc2.homeCode()
hubHome.value = #"{"ok":1,"code":"34970112332","qr":"MT:Y"}"#
let noHome = try await hc2.homeCode()
check(withHome.code == "34970112332" && withHome.qr == "MT:Y" && withHome.home == 1 && noHome.home == 0, "Apple Home's code from the hub, with and without home")
let waitingInfo = try JSONDecoder().decode(HubInfo.self, from: Data(hubInfoJSON("x", hubCid: nil).utf8))
let inInfo = try JSONDecoder().decode(HubInfo.self, from: Data(hubInfoJSON("x", hubCid: nil).replacingOccurrences(of: #""key":1"#, with: #""key":2"#).utf8))
check(waitingInfo.c[0].hubWaiting && !inInfo.c[0].hubWaiting, "the hub waits on a controller while its key is 1")

// ---- Bluetooth setup's wire (Shared/Bluetooth.swift)
let bwHello = try await BluetoothWire { d in d == Data("H".utf8) ? Data("2".utf8) + helloData : Data("4".utf8) }.hello()
check(bwHello.id == "6055f9aabb0c" && bwHello.boot == "a1b2c3d4", "a hello over Bluetooth decodes")
check(await thrown { try await BluetoothWire { _ in Data("x{}".utf8) }.hello() } == "The controller gave a bad answer.", "a first byte that is not a digit")
check(await thrown { try await BluetoothWire { _ in Data() }.hello() } == "The controller gave a bad answer.", "no answer at all")
check(await thrown { try await BluetoothWire { _ in Data("4{}".utf8) }.hello() } == "That is not a Tilt controller.", "a refused hello")
let bleSide = PairingSide(extra: ["owner": 1]), bleSent = Cell(Data())
let blePair = try await BluetoothWire { d in bleSent.value = d; return Data("2".utf8) + bleSide.answer(Data(d.dropFirst())).1 }.pair(phoneName: "Sam")
check(bleSent.value.first == UInt8(ascii: "P") && bytes(blePair.key) == bleSide.key && blePair.owner, "Pairing over Bluetooth: 'P' and the request, the same key")
let refusing = BluetoothWire { _ in Data("4".utf8) }.client(bp, boot: fboot)
check(await thrown { try await refusing.go(blind: 0, tilt: 0) } == "The controller refused the command.", "a sealed command over Bluetooth that is refused")
await refusing.transport.move(to: "elsewhere")
check(await refusing.transport.host == "bluetooth", "over Bluetooth the address never changes")

// ---- the demo room, more of it (Shared/Demo.swift)
check(Demo.shared.host == Demo.host, "the demo room's address")
await Demo.shared.move(to: "x")
try await demo.go(blind: 0, tilt: 50); try await demo.stop()
let held = try await demo.state()
check(held.mv == -1 && held.b.allSatisfy { $0.tgt == $0.tilt && $0.mov == 0 }, "stop holds each blind where it is")
let heldTilt = held.b[0].tilt ?? 0
await demo.jog(blind: 0, dir: -1, percent: 10)
check(try await demo.state().b[0].tgt == heldTilt - 8, "one jog moves a blind by 8")
let slot3 = SchedSlot(on: 1, days: 62, mask: 3, min: 450, tilt: -100, kind: 0, off: 0, ramp: 5, gid: 99)
try await demo.setSchedule(slot: 3, slot3, held: .empty)
var demoSched = try await demo.schedules()
check(demoSched.sched[3] == SchedSlot(on: 1, days: 62, mask: 3, min: 450, tilt: -100, kind: 0, off: 0, ramp: 5, gid: 99, fat: 0, fwhy: 0), "a Schedule written to the demo room reads back")
let lastFire = demoSched.sched[0].fat ?? 0
var sameSlot0 = demoSched.sched[0]; sameSlot0.ramp = 3
try await demo.setSchedule(slot: 0, sameSlot0, held: SlotHeld(demoSched.sched[0]))
demoSched = try await demo.schedules()
check(lastFire > 0 && demoSched.sched[0].fat == lastFire && demoSched.sched[0].ramp == 3, "the same Schedule edited: its last run stays")
var otherSlot0 = sameSlot0; otherSlot0.gid = 7
try await demo.setSchedule(slot: 0, otherSlot0, held: SlotHeld(sameSlot0))
check(try await demo.schedules().sched[0].fat == 0, "a new Schedule in a slot: its last run is cleared")
let demoScene = SceneSlot(gid: 31, ver: 2, name: "Read", sym: "book", mask: 1, t: [40, 0, 0])
try await demo.setScene(demoScene)
check(try await demo.scenes()?.contains(demoScene) == true, "a Scene written to the demo room reads back")
try await demo.setScene(SceneSlot(gid: 31, ver: 3, name: "", sym: "", mask: 0, t: []))
check(try await demo.scenes()?.contains { $0.gid == 31 } == false, "a Scene written with mask 0 is removed")
try await demo.setName("Den"); try await demo.setCloseUp(false); try await demo.setFollow(true); try await demo.setSameTime(false); try await demo.setHomeSeparate(true)
try await demo.setBlindName(blind: 1, "Center"); try await demo.setHidden(blind: 2, true); try await demo.setHidden(blind: 0, false)
let demoSet = try await demo.config()
check(demoSet.name == "Den" && demoSet.closeUp == 0 && demoSet.sync == 1 && demoSet.par == 0 && demoSet.hksep == 1, "each demo room setting reads back")
check(demoSet.b.map(\.name) == ["Left", "Center", "Right"] && demoSet.b.map(\.hid) == [0, 0, 1], "a blind's name and hidden read back")
try await demo.goAll(to: "close")
check(try await demo.state().b.map(\.tgt) == [-100, -100, held.b[2].tilt], "close with slats down, a hidden blind left where it is")
let demoPeople = try await demo.people()
check(demoPeople.count == 1 && demoPeople[0].me == 1 && demoPeople[0].owner == 1, "the demo room's People: this phone, an Owner")
check(await demo.developerInfo().isEmpty, "the demo room has no developer info")
try await demo.setName("Living Room (Demo)"); try await demo.setCloseUp(true); try await demo.setFollow(false); try await demo.setSameTime(true); try await demo.setHomeSeparate(false)
try await demo.setBlindName(blind: 1, "Middle"); try await demo.setHidden(blind: 2, false)

// ---- the demo hub, more of it (Shared/DemoHub.swift)
check(DemoHub.shared.host == Demo.host, "the demo hub's address")
await DemoHub.shared.move(to: "x")
let approveGone = await thrown { try await dh.letIn(cid: "zz", owner: false, access: .all) }, approveIn = await thrown { try await dh.letIn(cid: "demo", owner: true, access: .all) }
check(approveGone == "No such phone" && approveIn == "No such phone", "approving a phone that is not there, or not waiting: no such phone")
try await dh.rename(to: "Sam")
check(try await dh.people().first?.name == "Sam", "this phone's new name on the demo hub")
check(await thrown { try await dh.rename(to: "") } == "A name is needed", "an empty name is refused")
check(await thrown { try await dh.revoke(cid: "demo") } == "You cannot remove yourself", "you cannot remove yourself")
try await dh.revoke(cid: "zz")
check(try await dh.people().count == 1, "removing a phone that is not there removes nobody")
let demoBackups = try await dh.backups(), demoBackup = await thrown { try await dh.backup("a1") }
check(demoBackups.isEmpty && demoBackup == "No backup of that controller", "the demo hub has no backups")
check(await thrown { try await dh.shareCode() } == "Apple Home is not available in the demo.", "no home code in the demo")
let demoLeave = await thrown { try await dh.leave() }, demoReset = await thrown { try await dh.resetPeople() }
check(demoLeave == "The demo hub keeps its owner" && demoReset == "The demo hub keeps its owner", "leave and reset are refused")

// ---- words (Shared/Words.swift, Shared/SchedulePlan.swift)
func blindState(tilt: Double? = 0, tgt: Double? = nil, pres: Int = 1, seen: Int = 1, cal: Int = 1, mov: Int = 0, q: Int = 0, last: String = "") -> BlindState {
    BlindState(name: "B", hid: 0, pres: pres, seen: seen, cal: cal, tilt: tilt, tgt: tgt, mov: mov, q: q, fav: 0, ang: nil, last: last)
}
check(TiltWords.status(blindState(pres: 0)) == "Not connected" && TiltWords.status(blindState(cal: 0)) == "Setup required", "status: not connected, setup required")
check(TiltWords.status(blindState(tgt: 100, mov: 1)) == "Moving to closed, slats up" && TiltWords.status(blindState(q: 1)) == "Waiting its turn", "status: moving, waiting its turn")
check(TiltWords.status(blindState(last: "blocked: no turn")) == "Did not move" && TiltWords.status(blindState(tilt: -50)) == "50% toward down", "status: did not move, the tilt")
func roomOf(_ b: [BlindState], mv: Int = -1) -> ControllerState {
    ControllerState(v: "2.3.0", name: "Den", batt: batt0, closeUp: 1, sync: 0, mv: mv, hk: nil, asks: nil, hkey: nil, me: nil, gentle: nil, topic: nil, b: b)
}
check(TiltWords.room(roomOf([blindState(cal: 0)])) == "Needs setup" && TiltWords.room(roomOf([blindState()], mv: 0)) == "Moving", "room: needs setup, moving")
check(TiltWords.room(roomOf([blindState(tilt: 50), blindState(tilt: 55)])) == "50% toward up" && TiltWords.room(roomOf([blindState(tilt: 0), blindState(tilt: 60)])) == "Mixed tilts", "room: one tilt, mixed tilts")
check(TiltWords.room(roomOf([blindState(tilt: nil)])) == "1 blind" && TiltWords.room(roomOf([blindState(tilt: nil), blindState(tilt: nil)])) == "2 blinds", "room: no tilts read yet")
check(TiltWords.short(roomOf([blindState(cal: 0)])) == "Needs setup" && TiltWords.short(roomOf([blindState()], mv: 1)) == "Moving", "short: needs setup, moving")
check(TiltWords.short(roomOf([blindState(tilt: 3), blindState(tilt: -5)])) == "Open" && TiltWords.short(roomOf([blindState(tilt: 100), blindState(tilt: -95)])) == "Closed", "short: open, closed")
check(TiltWords.short(roomOf([blindState(tilt: 50), blindState(tilt: -30)])) == "40% closed", "short: how far closed on average")
check(TiltWords.lightTrigger(3).contains("get light, within 90 minutes of sunrise") && TiltWords.lightTrigger(4).contains("get dark, within 90 minutes of sunset"), "the light triggers' explanation")
check(TiltWords.action(50) == "50% toward up" && Schedule(tilt: -100).actionText == "Close down", "a Schedule's action")
check([127, 62, 65, 0].map { Schedule(days: $0).daysText } == ["Every day", "Weekdays", "Weekends", "Never"] && Schedule(days: 0b1010).daysText == "Mon Wed", "a Schedule's days")
check(Schedule.clock(7 * 60 + 30).contains("7:30") && Schedule(kind: 0, minute: 7 * 60 + 30).whenText == Schedule.clock(450), "a clock time")

// ---- the Schedules screen's store (Shared/ScheduleStore.swift), against fake controllers
/// A controller that answers /api/cfg with `cfg` (changed between loads), takes every /api/sched, and records both.
/// With `down`, it does not answer at all.
struct SchedDevice: ControllerTransport {
    let name: String, log: Recorder, cfg: Cell<String>, down: Cell<Bool>
    var host: String { name }
    func move(to host: String) async {}
    func call(_ c: String) async throws -> Data {
        if down.value { throw TiltError("\(name) is not answering") }
        log.add("\(name) \(c)")
        return Data((c == Api.config ? cfg.value : #"{"ok":1}"#).utf8)
    }
}
@MainActor final class FakeHolder: ScheduleHolder {
    nonisolated let id: String
    let scheduleName: String, client: ControllerClient
    let cfg: Cell<String>, down = Cell(false)
    init(_ id: String, name: String, log: Recorder, cfg: String) {
        self.id = id; scheduleName = name; self.cfg = Cell(cfg)
        client = ControllerClient(transport: SchedDevice(name: id, log: log, cfg: self.cfg, down: down))
    }
}
/// A /api/cfg answer: 8 slots (slot 0 as given), a panel, and today's sunrise and sunset (0 = no location); `there`:
/// the Ports its board has (nil: not said, as older firmware).
func schedCfg(slot0: SchedSlot = .empty, rise: Int = 1_795_780_000, panel: Int = 1, there: Int? = nil) -> String {
    let empty = #"{"on":0,"days":127,"mask":0,"min":480,"tilt":0,"kind":0,"off":0,"ramp":0,"gid":0}"#
    let s0 = "{\"on\":\(slot0.on),\"days\":\(slot0.days),\"mask\":\(slot0.mask),\"min\":\(slot0.min),\"tilt\":\(slot0.tilt),\"kind\":\(slot0.kind),\"off\":\(slot0.off),\"ramp\":\(slot0.ramp),\"gid\":\(slot0.gid)}"
    let sun = rise == 0 ? "[0,0]" : "[\(rise),\(rise + 36_000)]"
    return "{\"ports\":3,\(there.map { "\"there\":\($0)," } ?? "")\"slots\":8,\"sched\":[\(([s0] + Array(repeating: empty, count: 7)).joined(separator: ","))],\"sun\":\(sun),\"panel\":\(panel)}"
}
let schedLog = Recorder()
let sunrise1 = SchedSlot(on: 1, days: 127, mask: 7, min: 480, tilt: 0, kind: 1, off: 0, ramp: 0, gid: 11)   // an old sunrise Schedule
let denC = FakeHolder("den", name: "Den", log: schedLog, cfg: schedCfg())
let dining = FakeHolder("dining", name: "Dining room blinds", log: schedLog, cfg: schedCfg(slot0: sunrise1, rise: 0))
var remembered: [(Date, Date)] = []
let store = AutomationStore(remember: { remembered.append(($0, $1)) })
await store.load([denC, dining])
check(store.noPlace == ["dining"], "the controller that sent sun [0,0] has no location; the other has one")
check(store.hasPlace && store.sun?.rise == Date(timeIntervalSince1970: 1_795_780_000), "today's sunrise comes from the controller that has a location")
check(remembered.count == 1 && remembered[0].0 == Date(timeIntervalSince1970: 1_795_780_000), "only a real sunrise is passed on to the sky colors, never 0 (1970)")
check(store.placeButton == "Set Location for Sunrise and Sunset", "one controller without a location: the button says Set, not Update")
check(store.schedules.count == 1 && store.schedules[0].kind == 1, "the old sunrise Schedule is listed")
check(store.notes(store.schedules[0]) == [ScheduleNote(text: TiltWords.oldSchedule), ScheduleNote(text: "Will not run: no location on Dining room blinds. Tap Set Location below.", warn: true)],
      "an old sunrise Schedule on a controller with no location: where it belongs now, and that it will not run, by name")
var sunriseOff = store.schedules[0]; sunriseOff.on = false
check(store.notes(sunriseOff) == [ScheduleNote(text: TiltWords.oldSchedule)], "turned off: no will-not-run warning")
check(store.notes(Schedule(kind: 0, targets: [BlindTarget(controller: "dining", blind: 0)])) == [ScheduleNote(text: TiltWords.oldSchedule)], "a clock Schedule needs no location: no warning")
check(store.notes(Schedule(kind: 3, targets: [BlindTarget(controller: "den", blind: 0)])).isEmpty, "a light Schedule where there is a location: no lines")
// a light Schedule on both: refused, and nothing at all is sent (not even to the controller that has a location)
let both2 = Schedule(id: 77, kind: 3, targets: [BlindTarget(controller: "den", blind: 0), BlindTarget(controller: "dining", blind: 0)])
let sentBefore = schedLog.all.count
do { try await store.save(both2, controllers: [denC, dining]); check(false, "a light Schedule on a controller with no location is refused") }
catch { check(error.localizedDescription == "Dining room blinds has no location, so this Schedule would never run. Tap Set Location, then save again.", "the refusal names the controller (got \(error.localizedDescription))") }
check(!schedLog.all.dropFirst(sentBefore).contains { $0.contains("/api/sched") }, "a refused save writes nothing to any controller")
// turning the old one off works with no location, and is written to the controller that holds it
try await store.save(sunriseOff, controllers: [denC, dining])
let offWrites = schedLog.all.dropFirst(sentBefore).filter { $0.contains("/api/sched") }
check(offWrites == ["dining " + ControllerClient.scheduleCommand(slot: 0, SchedSlot(on: 0, days: 127, mask: 7, min: 480, tilt: 0, kind: 1, off: 0, ramp: 0, gid: 11), held: SlotHeld(gid: 11, mask: 7))], "turning it off writes on=0 to its own slot, and nothing else (got \(offWrites))")
check(schedLog.all.last == "dining " + Api.config, "after a save the store reads the controllers again")
// the location is set on Dining and taken away on Den: the next load shows both at once, nothing left over
dining.cfg.value = schedCfg(slot0: sunrise1); denC.cfg.value = schedCfg(rise: 0)
await store.load([denC, dining])
check(store.noPlace == ["den"], "Den lost its location, Dining has one now")
dining.cfg.value = schedCfg(slot0: sunrise1, rise: 0)
await store.load([denC, dining])
check(!store.hasPlace && store.sun == nil, "no controller has a location any more: no sunrise left over from before")
check(store.placeButton == "Set Location for Sunrise and Sunset", "and the button says Set")
// a controller that does not answer: not judged as having no location, and a save that covers it names it
denC.down.value = true; dining.cfg.value = schedCfg(slot0: sunrise1)
await store.load([denC, dining])
check(store.noPlace.isEmpty && store.hasPlace, "a controller that does not answer is not called one with no location")
check(store.placeButton == "Update Location for Sunrise and Sunset", "every controller that answered has one: Update")
check(store.everyBlind([denC, dining]).count == 6, "every Port of both controllers, the one not answering too (its last known limits)")
do { try await store.save(both2, controllers: [denC, dining]); check(false, "a save covering a controller that did not answer is refused") }
catch { check(error.localizedDescription == "Den did not answer. Try again when it is reachable.", "it names the silent controller (got \(error.localizedDescription))") }
denC.down.value = false
check(TiltWords.planProblem(.full(controller: "den"), name: { $0 == "den" ? "Den" : "?" }, slots: { _ in 8 }) == "Den already has 8 schedules.", "a full controller: its name and slot count")
check(TiltWords.planProblem(.noLight(controller: "x"), name: { _ in "Hall" }, slots: { _ in 0 }).hasPrefix("Hall needs a firmware update"), "old firmware: named")
// a new light Schedule on two controllers with a location: one slot on each
denC.cfg.value = schedCfg()
await store.load([denC, dining])
let sentNew = schedLog.all.count
try await store.save(both2, controllers: [denC, dining])
let newWrites = schedLog.all.dropFirst(sentNew).filter { $0.contains("/api/sched") }.sorted()
check(newWrites.count == 2 && newWrites[0].hasPrefix("den /api/sched?i=0&") && newWrites[1].hasPrefix("dining /api/sched?i=1&") && newWrites.allSatisfy { $0.contains("kind=3") && $0.contains("gid=77") },
      "a light Schedule goes to the first free slot on each controller (Dining's slot 0 is taken) (got \(newWrites))")
// a board with Port 1 only (#386): "all blinds" leaves its missing Ports out, and so does a save's mask
denC.cfg.value = schedCfg(there: 1)
await store.load([denC, dining])
check(store.everyBlind([denC, dining]) == Set([BlindTarget(controller: "den", blind: 0)] + (0..<3).map { BlindTarget(controller: "dining", blind: $0) }),
      "every Port of a one-port board and a three-port one: four")
let sentOne = schedLog.all.count
try await store.save(Schedule(id: 78, kind: 0, targets: [BlindTarget(controller: "den", blind: 0), BlindTarget(controller: "den", blind: 2)]), controllers: [denC, dining])
let oneWrites = schedLog.all.dropFirst(sentOne).filter { $0.contains("/api/sched") }
check(oneWrites.count == 1 && oneWrites[0].hasPrefix("den /api/sched?i=0&") && oneWrites[0].contains("&mask=1&"), "a save on the one-port board: Port 3's bit is left out (got \(oneWrites))")
check(Schedule().kind == 3 && Schedule().isLight, "a new Schedule starts as a light one (ADR 0007)")

// ---- two phones on one controller, and two saves on one phone (#372): a fake controller that keeps its slots and
// follows the controller's rule for a write that says what the slot held
func slotJSON(_ s: SchedSlot) -> String {
    "{\"on\":\(s.on),\"days\":\(s.days),\"mask\":\(s.mask),\"min\":\(s.min),\"tilt\":\(s.tilt),\"kind\":\(s.kind),\"off\":\(s.off),\"ramp\":\(s.ramp),\"gid\":\(s.gid)}"
}
actor SlotBox {
    private(set) var slots = Array(repeating: SchedSlot.empty, count: 8)
    private(set) var log: [String] = []
    private var checks = true            // false: firmware from before #372, which writes whatever it is sent
    private var refuseAll = false        // answers "schedule changed" to every slot write
    func set(checks: Bool) { self.checks = checks }
    func set(refuseAll: Bool) { self.refuseAll = refuseAll }
    func put(_ i: Int, _ s: SchedSlot) { slots[i] = s }
    func writes() -> [String] { log.filter { $0.hasPrefix("/api/sched") } }
    func handle(_ c: String) -> Data {
        log.append(c)
        if c == Api.config {
            return Data("{\"ports\":3,\"slots\":8,\"sched\":[\(slots.map(slotJSON).joined(separator: ","))],\"sun\":[1795780000,1795816000],\"panel\":1}".utf8)
        }
        guard c.hasPrefix("/api/sched?") else { return Data(#"{"ok":1}"#.utf8) }
        var q: [String: String] = [:]
        for kv in c.dropFirst("/api/sched?".count).split(separator: "&") { let p = kv.split(separator: "=", maxSplits: 1); q[String(p[0])] = p.count > 1 ? String(p[1]) : "" }
        let n = { (k: String) in Int(q[k] ?? "") ?? 0 }
        let v = SchedSlot(on: n("on"), days: n("days"), mask: n("mask"), min: n("min"), tilt: n("tilt"), kind: n("kind"), off: n("off"), ramp: n("ramp"), gid: UInt32(q["gid"] ?? "") ?? 0)
        let i = n("i"), seen = SlotHeld(gid: UInt32(q["wgid"] ?? "") ?? 0, mask: n("wmask"))
        if refuseAll || (checks && q["wmask"] != nil && !SlotHeld.writeAllowed(now: SlotHeld(slots[i]), held: seen, write: SlotHeld(v))) {
            return Data(#"{"ok":0,"err":"schedule changed"}"#.utf8)
        }
        slots[i] = v
        return Data(#"{"ok":1}"#.utf8)
    }
}
/// Holds back the first command that reaches it until it is opened, and tells when one has reached it.
actor Gate {
    private var used = false, isOpen = false
    private var held: [CheckedContinuation<Void, Never>] = [], watchers: [CheckedContinuation<Void, Never>] = []
    func pass() async {
        if used { return }
        used = true
        watchers.forEach { $0.resume() }; watchers = []
        if !isOpen { await withCheckedContinuation { held.append($0) } }
    }
    func reached() async { if !used { await withCheckedContinuation { watchers.append($0) } } }
    func open() { isOpen = true; held.forEach { $0.resume() }; held = [] }
}
/// One phone's way to the box. `gate` holds back this phone's first command that starts with `at`.
struct BoxLink: ControllerTransport {
    let box: SlotBox; var gate: Gate? = nil; var at = ""
    var host: String { "box" }
    func move(to host: String) async {}
    func call(_ c: String) async throws -> Data {
        if let gate, c.hasPrefix(at) { await gate.pass() }
        return await box.handle(c)
    }
}
@MainActor final class BoxHolder: ScheduleHolder {
    nonisolated let id = "den"
    let scheduleName = "Den", client: ControllerClient
    init(_ link: BoxLink) { client = ControllerClient(transport: link) }
}
func lightOn(_ id: UInt32, tilt: Int = 0) -> Schedule { Schedule(id: id, kind: 3, tilt: tilt, targets: [BlindTarget(controller: "den", blind: 0)]) }
func gids(_ box: SlotBox) async -> [UInt32] { await box.slots.filter { $0.mask != 0 }.map(\.gid).sorted() }

// two phones save a new Schedule from the same read: phone A's write waits until phone B's whole save has run
do {
    let box = SlotBox(), gate = Gate()
    let phoneA = BoxHolder(BoxLink(box: box, gate: gate, at: "/api/sched")), phoneB = BoxHolder(BoxLink(box: box))
    let storeA = AutomationStore(remember: { _, _ in }), storeB = AutomationStore(remember: { _, _ in })
    await storeA.load([phoneA]); await storeB.load([phoneB])
    let saveA = Task { @MainActor in try await storeA.save(lightOn(501), controllers: [phoneA]) }
    await gate.reached()
    try await storeB.save(lightOn(502), controllers: [phoneB])
    await gate.open()
    let resultA = await saveA.result
    check((try? resultA.get()) != nil, "phone A's save did not throw (got \(resultA))")
    check(await gids(box) == [501, 502], "both Schedules are on the controller, in two slots (got \(await gids(box)))")
    check(Set(storeA.schedules.map(\.id)) == [501, 502], "phone A lists both")
}
// phone B deletes X and puts Y in its slot; phone A, on its old list, deletes X, then edits it
do {
    let box = SlotBox()
    let phoneA = BoxHolder(BoxLink(box: box)), phoneB = BoxHolder(BoxLink(box: box))
    let storeA = AutomationStore(remember: { _, _ in }), storeB = AutomationStore(remember: { _, _ in })
    try await storeB.save(lightOn(601), controllers: [phoneB])
    await storeA.load([phoneA])
    check(storeA.schedules.map(\.id) == [601], "phone A sees X")
    try await storeB.save(lightOn(601), delete: true, controllers: [phoneB])
    try await storeB.save(lightOn(602), controllers: [phoneB])
    check(await box.slots[0].gid == 602, "Y took X's slot")
    try await storeA.save(lightOn(601), delete: true, controllers: [phoneA])
    check(await gids(box) == [602], "phone A's delete of X: Y is still there")
    try await storeA.save(lightOn(601, tilt: 50), controllers: [phoneA])
    let after = await box.slots
    check(after[0].gid == 602 && after.contains { $0.gid == 601 && $0.tilt == 50 && $0.mask != 0 }, "phone A's edit of X: Y is still there, X in another slot")
}
// two saves started together on one phone: one after the other, each from its own fresh read
do {
    let box = SlotBox(), phone = BoxHolder(BoxLink(box: box)), store1 = AutomationStore(remember: { _, _ in })
    await store1.load([phone])
    let first = Task { @MainActor in try await store1.save(lightOn(701), controllers: [phone]) }
    let second = Task { @MainActor in try await store1.save(lightOn(702), controllers: [phone]) }
    let r1 = await first.result, r2 = await second.result
    check((try? r1.get()) != nil && (try? r2.get()) != nil, "both saves went through (got \(r1), \(r2))")
    let writes = await box.writes()
    check(await gids(box) == [701, 702] && writes.count == 2 && writes[0].hasPrefix("/api/sched?i=0&") && writes[1].hasPrefix("/api/sched?i=1&"),
          "two slots are used, each write planned from a fresh read (got \(writes))")
    check(Set(store1.schedules.map(\.id)) == [701, 702], "both Schedules are listed")
}
// a save started while a load waits on the controller: it waits for the load, then reads and writes
do {
    let box = SlotBox(), gate = Gate()
    let phone = BoxHolder(BoxLink(box: box, gate: gate, at: Api.config)), store1 = AutomationStore(remember: { _, _ in })
    let loading = Task { @MainActor in await store1.load([phone]) }
    await gate.reached()
    let saving = Task { @MainActor in try await store1.save(lightOn(801), controllers: [phone]) }
    for _ in 0..<10 { await Task.yield() }
    await gate.open()
    await loading.value
    let r = await saving.result
    check((try? r.get()) != nil, "no \"did not answer\" for a controller that answers (got \(r))")
    check(await box.slots[0].gid == 801 && store1.schedules.map(\.id) == [801], "written to the right slot, and listed")
}
// a controller that refuses twice: one more try, then plain words, and the list is what the controller holds
do {
    let box = SlotBox()
    await box.put(3, SchedSlot(on: 1, days: 127, mask: 1, min: 0, tilt: 0, kind: 3, off: 0, ramp: 0, gid: 901))
    await box.set(refuseAll: true)
    let phone = BoxHolder(BoxLink(box: box)), store1 = AutomationStore(remember: { _, _ in })
    do { try await store1.save(lightOn(902), controllers: [phone]); check(false, "a save refused twice throws") }
    catch { check(error.localizedDescription == "Another phone changed the schedules just now. Check the list and save again.", "the plain sentence (got \(error.localizedDescription))") }
    check(await box.writes().count == 2, "the write was tried twice, no more")
    check(store1.schedules.map(\.id) == [901], "the list is what the controller holds")
}
// a controller from before #372 ignores wgid and wmask: a save writes as before, after one fresh read
do {
    let box = SlotBox()
    await box.set(checks: false)
    await box.put(0, SchedSlot(on: 1, days: 127, mask: 1, min: 0, tilt: 0, kind: 3, off: 0, ramp: 0, gid: 1001))
    let phone = BoxHolder(BoxLink(box: box)), store1 = AutomationStore(remember: { _, _ in })
    try await store1.save(lightOn(1002), controllers: [phone])
    let log = await box.log
    check(log.count == 3 && log[0] == Api.config && log[1].hasPrefix("/api/sched?i=1&") && log[2] == Api.config, "a read, the write to the slot free in it, a read (got \(log))")
    check(await gids(box) == [1001, 1002], "both kept")
}
// today's sunrise kept for the sky colors: minutes after midnight, in the phone's own time zone, under Theme's keys
let sunDefaults = UserDefaults(suiteName: "tilt-tests-sun")!
sunDefaults.removePersistentDomain(forName: "tilt-tests-sun")
var chicago = Calendar(identifier: .gregorian); chicago.timeZone = TimeZone(identifier: "America/Chicago")!
SunMemory.remember(rise: Date(timeIntervalSince1970: 1_795_784_400), set: Date(timeIntervalSince1970: 1_795_820_400), in: sunDefaults, calendar: chicago)   // 2026-11-27 7:00 and 17:00 CST
check(sunDefaults.double(forKey: "sun.rise") == 7 * 60 && sunDefaults.double(forKey: "sun.set") == 17 * 60, "kept as local minutes after midnight (got \(sunDefaults.double(forKey: "sun.rise")), \(sunDefaults.double(forKey: "sun.set")))")
let themeSource = (try? String(contentsOfFile: "Tilt/Theme.swift", encoding: .utf8)) ?? ""
check(themeSource.contains("forKey: \"\(SunMemory.riseKey)\"") && themeSource.contains("forKey: \"\(SunMemory.setKey)\""), "the sky reads the same keys the store writes")
// the editor's rules (ScheduleForm)
let room = Schedule.everyPort([("den", .fallback), ("dining", .fallback)])
let lit = ["den": 1, "dining": 0], dark = ["den": 0, "dining": 0]
var form = ScheduleForm(schedule: Schedule(kind: 3, targets: room), isNew: true, all: true, everyBlind: room, panels: lit)
check(form.kinds == [3, 4] && form.canSave && form.footer == TiltWords.lightTrigger(3), "a new Schedule where a panel was seen: light or dark, and it can be saved")
form.panels = dark
check(form.kinds.isEmpty && !form.canSave && form.footer == TiltWords.noLightYet, "no panel seen anywhere: nothing to pick, no Save, and the footer says why")
form.panels = lit; form.all = false; form.schedule.targets = [BlindTarget(controller: "dining", blind: 0)]
check(form.kinds.isEmpty && !form.canSave, "only blinds on a controller with no panel picked: the light kinds go, Save goes")
form.schedule.targets = []
check(!form.canSave, "no blinds picked: no Save")
form.schedule.targets = [BlindTarget(controller: "den", blind: 1)]; form.schedule.days = 0
check(form.kinds == [3, 4] && !form.canSave, "no days: no Save")
form.schedule.days = 127; form.schedule.kind = 1
check(!form.canSave, "a new Schedule can never be saved as sunrise, even if its kind was set to it some other way")
var oldForm = ScheduleForm(schedule: Schedule(on: true, kind: 1, targets: room), isNew: false, all: true, everyBlind: room, panels: dark)
check(oldForm.kinds == [1] && oldForm.canSave && oldForm.footer == TiltWords.oldSchedule + ".", "an old sunrise Schedule, no panel: it keeps its kind, can be saved (to turn it off), and says to move it")
oldForm.panels = lit
check(oldForm.kinds == [1, 3, 4], "with a panel it can also become a light one")
oldForm.schedule.kind = 4
check(oldForm.kinds == [3, 4] && oldForm.footer == TiltWords.lightTrigger(4), "once changed to light, sunrise is no longer offered back")

// ---- joining a Tilt Hub gives its controllers (#300): Hub access, the hub's Join for each controller, the welcome
check(HubApi.letIn(cid: "bb", owner: true, access: .only(["c1"])) == "/api/approve?cid=bb&ok=1&owner=1&all=1", "let in as an Owner: every room, the ids ignored")
check(HubApi.letIn(cid: "bb", owner: false, access: .all) == "/api/approve?cid=bb&ok=1&owner=0&all=1", "let in as a Guest with every room")
check(HubApi.letIn(cid: "bb", owner: false, access: .only(["c1", "c2"])) == "/api/approve?cid=bb&ok=1&owner=0&ids=c1,c2", "let in as a Guest with two rooms")
check(HubApi.decline(cid: "bb") == "/api/approve?cid=bb&ok=0&owner=0", "decline")
check(HubApi.access(cid: "bb", .only(["c1"])) == "/api/access?cid=bb&ids=c1" && HubApi.access(cid: "bb", .all) == "/api/access?cid=bb&all=1", "change a Guest's rooms")
check(HubApi.join(controller: "c1", pub: "a+b/c=") == "/api/join?id=c1&pub=a%2Bb%2Fc%3D", "join one controller through the hub: the key percent-encoded")
check(HubApi.have(controller: "c1", cid: "0011") == "/api/have?id=c1&cid=0011", "tell the hub which key is this phone's")
let pkOld = try? JSONDecoder().decode(PhoneKey.self, from: Data(#"{"cid":"a","name":"A","owner":0,"me":0,"wait":0,"code":""}"#.utf8))
let pkNew = try? JSONDecoder().decode(PhoneKey.self, from: Data(#"{"cid":"a","name":"A","owner":0,"me":0,"wait":0,"code":"","all":0,"ids":["c1"]}"#.utf8))
check(pkOld?.all == nil && pkOld?.access == .all && pkNew?.access == .only(["c1"]), "PhoneKey: an older hub (no all, ids) reads as all; a newer one as said")
check(HubAccess(all: 1, ids: ["x"]) == .all && HubAccess(all: 0, ids: nil) == .only([]), "Hub access from the list")
let oldRecord = try? JSONDecoder().decode(ControllerRecord.self, from: Data(#"{"id":"c1","name":"Den","host":"h/c/c1","cid":"01","owner":false}"#.utf8))
check(oldRecord?.id == "c1" && oldRecord?.viaHub == nil, "a ControllerRecord saved by an older build opens (no viaHub)")
var viaRecord = ControllerRecord(id: "c1", name: "Den", host: "h/c/c1", cid: "01", owner: false); viaRecord.viaHub = true
check((try? JSONDecoder().decode(ControllerRecord.self, from: JSONEncoder().encode(viaRecord)))?.viaHub == true, "viaHub is kept")

/// A Tilt Hub with controllers behind it: /api/info lists them, /api/join runs each one's half of Pairing
/// (PairingSide), as hub_people.h hubJoin does with the controller. `why`: a controller that does not let in, and why.
final class ScriptedHub: @unchecked Sendable {
    let lock = NSLock()
    var ids: [String], sides: [String: PairingSide] = [:], why: [String: String] = [:], log: [String] = []
    var badCheck: Set<String> = []
    init(_ ids: [String]) { self.ids = ids }
    func info() -> HubInfo {
        lock.lock(); defer { lock.unlock() }
        let c = ids.map { #"{"id":"\#($0)","name":"Room \#($0)","fw":"2.3.0","key":2,"seenS":1,"pct":80,"low":0,"rssi":-60,"lqi":3,"ota":0,"otaPct":0,"own":1}"# }
        return try! JSONDecoder().decode(HubInfo.self, from: Data((#"{"ok":1,"fw":"0.3.21","up":9,"ip":"10.0.0.2","wifi":-50,"ch":15,"c":["# + c.joined(separator: ",") + #"],"new":[]}"#).utf8))
    }
    func answer(_ c: String) -> String {
        lock.lock(); defer { lock.unlock() }
        log.append(c)
        let q = Dictionary(uniqueKeysWithValues: (c.split(separator: "?").dropFirst().first ?? "").split(separator: "&").map { kv in
            let p = kv.split(separator: "=", maxSplits: 1).map(String.init); return (p[0], (p.count > 1 ? p[1] : "").removingPercentEncoding ?? "") })
        guard cmdPath(c) == "/api/join", let id = q["id"] else { return #"{"ok":1}"# }
        if let w = why[id] { return #"{"ok":0,"err":"no","why":"\#(w)"}"# }
        let side = PairingSide(extra: ["owner": 0, "wait": 0, "topic": "t-\(id)"], badCheck: badCheck.contains(id))
        sides[id] = side
        let (_, d) = side.answer(try! JSONSerialization.data(withJSONObject: ["pub": q["pub"] ?? "", "name": "Sam"]))
        return String(decoding: d, as: UTF8.self)
    }
    var client: HubClient { HubClient(transport: ScriptedDevice(name: "hub", log: Recorder(), address: "10.0.0.2/hub") { self.answer($0) }) }
    func sent(_ prefix: String) -> Int { lock.lock(); defer { lock.unlock() }; return log.filter { $0.hasPrefix(prefix) }.count }
}
func joinedRooms(_ s: HubRooms.Sync) -> [String: Paired] {
    var out: [String: Paired] = [:]
    for (id, r) in s.rooms { if case let .joined(h, host, p) = r, h.id == id, host == "10.0.0.2/c/\(id)" { out[id] = p } }
    return out
}
func record(_ id: String, _ p: Paired) -> ControllerRecord { ControllerRecord(id: id, name: id, host: "10.0.0.2/c/\(id)", cid: p.cid.hex, owner: p.owner) }

// An Owner holding nothing: all 3, each with the key that controller made (it opens a frame the controller sealed).
let sh = ScriptedHub(["c1", "c2", "c3"])
let s3 = await HubRooms.sync(hub: sh.client, info: sh.info(), held: [], hubHost: "10.0.0.2", owner: true, phoneName: "Sam")
let j3 = joinedRooms(s3)
check(j3.count == 3 && s3.told.isEmpty, "an Owner holding nothing: 3 joined")
var opens = true
for (id, p) in j3 {
    let ck = SymmetricKey(data: sh.sides[id]!.key)
    let (pkt, _) = try Frame.seal("/api/s", key: ck, cid: p.cid, boot: Data([1, 2, 3, 4]), counter: 1)
    let box = try AES.GCM.SealedBox(nonce: AES.GCM.Nonce(data: pkt.dropFirst(8).prefix(12)), ciphertext: pkt.dropFirst(20).dropLast(16), tag: pkt.suffix(16))
    opens = opens && (try? AES.GCM.open(box, using: p.key, authenticating: Data("blinds-v1".utf8) + p.cid)) == Data("/api/s".utf8) && p.topic == "t-\(id)" && !p.waiting
}
check(opens, "each key opens a frame its controller sealed; in, not waiting")
// A Guest limited to one: the hub lists one.
let sg = ScriptedHub(["c2"])
check(joinedRooms(await HubRooms.sync(hub: sg.client, info: sg.info(), held: [], hubHost: "10.0.0.2", owner: false, phoneName: "Sam")).keys.sorted() == ["c2"], "a Guest limited to 1: 1 joined")
// One asleep: 2 joined, 1 asleep; the next sync with it awake gets the third. A controller added later comes the same way.
let sa = ScriptedHub(["c1", "c2", "c3"]); sa.why["c3"] = "asleep"
let sa1 = await HubRooms.sync(hub: sa.client, info: sa.info(), held: [], hubHost: "10.0.0.2", owner: false, phoneName: "Sam")
var gotAsleep = false; if case .asleep("Room c3") = sa1.rooms["c3"] { gotAsleep = true }
check(joinedRooms(sa1).count == 2 && gotAsleep, "one asleep: 2 joined, 1 asleep")
let held2 = joinedRooms(sa1).map { record($0.key, $0.value) }
sa.why = [:]
let sa2 = await HubRooms.sync(hub: sa.client, info: sa.info(), held: held2, hubHost: "10.0.0.2", owner: false, phoneName: "Sam")
check(joinedRooms(sa2).keys.sorted() == ["c3"] && sa.sent("/api/join") == 4, "awake: the third joined, the two held not joined again")
sa.ids.append("c4")
let sa3 = await HubRooms.sync(hub: sa.client, info: sa.info(), held: held2 + joinedRooms(sa2).map { record($0.key, $0.value) }, hubHost: "10.0.0.2", owner: false, phoneName: "Sam")
check(joinedRooms(sa3).keys.sorted() == ["c4"], "a controller added to the hub's list later: joined on the next sync")
// An Owner's key the hub did not make: one /api/have, and it is told; a viaHub one is not told again; a waiting request does not count.
let so = ScriptedHub(["c1", "c2"])
var waitingRec = ControllerRecord(id: "c2", name: "c2", host: "x", cid: "02", owner: false); waitingRec.waiting = true
let soS = await HubRooms.sync(hub: so.client, info: so.info(), held: [ControllerRecord(id: "c1", name: "c1", host: "x", cid: "0a", owner: true), waitingRec], hubHost: "10.0.0.2", owner: true, phoneName: "Sam")
check(soS.told == ["c1"] && so.sent("/api/have?id=c1&cid=0a") == 1 && joinedRooms(soS).keys.sorted() == ["c2"], "an Owner's held key: /api/have once; a waiting request is replaced by a key from the hub")
let soS2 = await HubRooms.sync(hub: so.client, info: so.info(), held: [viaRecord], hubHost: "10.0.0.2", owner: true, phoneName: "Sam")
check(soS2.told.isEmpty && so.sent("/api/have") == 1, "a key the hub made (viaHub): not told again")
check((await HubRooms.sync(hub: so.client, info: so.info(), held: [ControllerRecord(id: "c1", name: "c1", host: "x", cid: "0a", owner: false)], hubHost: "10.0.0.2", owner: false, phoneName: "Sam")).told.isEmpty,
      "a Guest never tells the hub which key is whose")
// Not kept: a check that does not match; why update and full; no hub at all.
let sb = ScriptedHub(["c1", "c2", "c3"]); sb.badCheck = ["c1"]; sb.why = ["c2": "update", "c3": "full"]
let sbS = await HubRooms.sync(hub: sb.client, info: sb.info(), held: [], hubHost: "10.0.0.2", owner: false, phoneName: "Sam")
var bad = false, upd = false, isFull = false
if case .refused(_, why: "check") = sbS.rooms["c1"] { bad = true }
if case .needsUpdate("Room c2") = sbS.rooms["c2"] { upd = true }
if case .refused(_, why: "full") = sbS.rooms["c3"] { isFull = true }
check(joinedRooms(sbS).isEmpty && bad && upd && isFull, "a Pairing answer whose check does not match is not kept; update; full")
check(sbS.rooms["c1"]?.gap == nil || sbS.rooms["c1"]?.gap?.why == .asleep, "a bad check shows as missing, to try again")
check(sbS.rooms["c2"]?.gap == .init(name: "Room c2", why: .update) && sbS.rooms["c3"]?.gap == .init(name: "Room c3", why: .full), "the gaps say why")
struct DeadHub: ControllerTransport { var host: String { "x" }; func move(to host: String) async {}; func call(_ c: String) async throws -> Data { throw URLError(.timedOut) } }
var dead = false
if case .asleep = await HubRooms.join(sb.info().c[0], hub: HubClient(transport: DeadHub()), hubHost: "x", phoneName: "Sam") { dead = true }
check(dead, "the hub out of reach: asleep, tried again later")
// The join goes on the slow channel of a real link.
let slowSide = SealedSide(), slowSeen = Cell(0)
let slowLink = Link(host: "h1", cid: fcid, key: fkey, send: { slowSide.send($0, $1, $2) }, slowSend: { slowSeen.value += 1; return slowSide.send($0, $1, $2) })
let (jst, _) = try await HubClient(transport: slowLink).join(controller: "c1", body: Data(#"{"pub":"P","name":"Sam"}"#.utf8))
check(jst == 200 && slowSeen.value == 1 && slowSide.log.last?.hasPrefix("h1 /api/join?id=c1&pub=P") == true, "a Join through the hub: sent on the slow channel")

// What the Blinds page says (HubWelcome) and the empty card rule.
let w0 = Date(timeIntervalSince1970: 1_800_000_000)
check(HubWelcome.of(inHub: false, owner: false, listed: nil, held: [], gaps: [], welcomedAt: nil) == nil, "waiting (not in yet): nothing new")
check(HubWelcome.of(inHub: true, owner: false, listed: nil, held: [], gaps: [], welcomedAt: nil) == .gettingBlinds, "just let in, the list not read yet: getting your blinds")
check(HubWelcome.of(inHub: true, owner: false, listed: ["c1", "c2"], held: ["c1"], gaps: [], welcomedAt: nil) == .gettingBlinds, "rooms still coming: getting your blinds")
check(HubWelcome.of(inHub: true, owner: false, listed: ["c1"], held: ["c1"], gaps: [], welcomedAt: nil, now: w0) == .youAreIn, "all in: you're in")
check(HubWelcome.of(inHub: true, owner: false, listed: ["c1"], held: ["c1"], gaps: [], welcomedAt: w0, now: w0 + 5) == .youAreIn, "for a few seconds")
check(HubWelcome.of(inHub: true, owner: false, listed: ["c1"], held: ["c1"], gaps: [], welcomedAt: w0, now: w0 + 60) == nil, "and never again")
let gap = HubWelcome.Gap(name: "Den", why: .asleep)
check(HubWelcome.of(inHub: true, owner: false, listed: ["c1", "c2"], held: ["c1"], gaps: [gap], welcomedAt: nil) == .missing([gap]), "one asleep: missing, with its name")
check(HubWelcome.of(inHub: true, owner: false, listed: [], held: [], gaps: [], welcomedAt: nil) == .noBlindsYet, "a hub with no controllers: no blinds yet")
check(HubWelcome.of(inHub: true, owner: true, listed: [], held: [], gaps: [], welcomedAt: nil) == nil && HubWelcome.of(inHub: true, owner: true, listed: nil, held: [], gaps: [], welcomedAt: nil) == nil,
      "an Owner's empty hub, or not read yet: nothing (its Add card)")
check(!HubWelcome.showsAddCard(inHub: true, owner: false, listed: nil) && !HubWelcome.showsAddCard(inHub: true, owner: false, listed: []) &&
      !HubWelcome.showsAddCard(inHub: true, owner: true, listed: nil) && !HubWelcome.showsAddCard(inHub: true, owner: true, listed: ["c1"]),
      "never the empty Add a New Device card while this phone is in a hub")
check(HubWelcome.showsAddCard(inHub: false, owner: false, listed: nil) && HubWelcome.showsAddCard(inHub: true, owner: true, listed: []), "no hub, or an Owner's hub with no controllers: the card")
check(TiltWords.welcome(.youAreIn) == ["You're in. These are the blinds on Tilt Hub."] && TiltWords.welcome(.gettingBlinds) == ["Getting your blinds…"] &&
      TiltWords.welcome(.noBlindsYet) == ["No blinds on this Tilt Hub yet. Its owner adds them."], "the welcome's words")
check(TiltWords.welcome(.missing([gap, .init(name: "Bed", why: .update), .init(name: "Hall", why: .full)])) ==
      ["Den is asleep. It will appear when it wakes.", "Bed needs an update before it can be shared. Its owner updates it in Settings.", "Hall has no room for another phone. Its owner can remove one in its People list."],
      "a line per missing room, saying why")
check(TiltWords.hubRole(owner: true) == "An owner can use every room, change settings, run Setup, and let in or remove people." &&
      TiltWords.hubRole(owner: false) == "A guest can open and close the blinds in the rooms you pick, and make or change scenes.", "the role lines")

// HubWatch's keeper: rooms kept, keys told, the welcome once per hub, the hub's rooms dropped together.
let wd = UserDefaults(suiteName: "tilt-tests-welcome")!; wd.removePersistentDomain(forName: "tilt-tests-welcome")
let clock = Cell(w0)
let keeper = await MainActor.run { HubRoomKeeper(defaults: wd, now: { clock.value }) }
let kHub = ScriptedHub(["c1", "c2"]); kHub.why["c2"] = "asleep"
let keptRooms = Cell<[ControllerRecord]>([]), dropped = Cell(0)
let defaultHeld = await MainActor.run { keeper.held().map(\.id) }
check(defaultHeld == TiltActions.records().map(\.id), "by default the rooms held are the app's published list")
let addBefore = await MainActor.run {
    keeper.attach(adopt: { h, host, p in keptRooms.value.append(ControllerRecord(adopting: h, host: host, paired: p)) }, drop: { dropped.value += 1 })
    keeper.held = { keptRooms.value }
    return keeper.showsAddCard && !keeper.inHub
}
check(addBefore, "not in a hub yet: the Add a New Device card")
await keeper.run(hub: kHub.client, info: kHub.info(), hubId: "hubA", hubHost: "10.0.0.2", owner: false, phoneName: "Sam")
var w1 = await MainActor.run { (keeper.welcome, keeper.listed, keptRooms.value.count) }
check(w1.0 == .missing([.init(name: "Room c2", why: .asleep)]) && w1.1 == ["c1", "c2"] && w1.2 == 1, "c1 kept, c2 asleep: the card names it")
check(await MainActor.run { keeper.inHub && !keeper.owner && !keeper.showsAddCard }, "in a hub as a Guest: never the Add card")
kHub.why = [:]
await keeper.run(hub: kHub.client, info: kHub.info(), hubId: "hubA", hubHost: "10.0.0.2", owner: false, phoneName: "Sam")
w1 = await MainActor.run { (keeper.welcome, keeper.listed, keptRooms.value.count) }
check(w1.0 == .youAreIn && w1.2 == 2 && wd.object(forKey: "hub.welcomed.hubA") as? Date == w0, "all in: you're in, the moment kept for this hub")
clock.value = w0 + 30
await keeper.run(hub: kHub.client, info: kHub.info(), hubId: "hubA", hubHost: "10.0.0.2", owner: false, phoneName: "Sam")
check(await MainActor.run { keeper.welcome } == nil && kHub.sent("/api/join") == 3, "later: nothing, and nothing joined again")
let quiet = await MainActor.run { (keeper.dropsQuietly(keptRooms.value[0]), keeper.dropsQuietly(ControllerRecord(id: "zz", name: "", host: "", cid: "", owner: false))) }
check(!quiet.0 && !quiet.1, "a room the hub still lists, or one that did not come through it: not dropped quietly")
kHub.ids = ["c2"]
await keeper.run(hub: kHub.client, info: kHub.info(), hubId: "hubA", hubHost: "10.0.0.2", owner: false, phoneName: "Sam")
check(await MainActor.run { keeper.dropsQuietly(keptRooms.value.first { $0.id == "c1" }!) }, "a room the hub no longer lists (unticked): dropped quietly")
await MainActor.run { keeper.forgotten() }
let cleared = await MainActor.run { keeper.listed == nil && keeper.welcome == nil && keeper.gaps.isEmpty }
check(dropped.value == 1 && cleared, "the hub forgot this phone: its rooms go together")
check(await MainActor.run { keeper.showsAddCard && !keeper.inHub }, "out of the hub: the Add card again")
let emptyHub = ScriptedHub([])
await keeper.run(hub: emptyHub.client, info: emptyHub.info(), hubId: "hubE", hubHost: "10.0.0.2", owner: true, phoneName: "Sam")
check(await MainActor.run { keeper.showsAddCard && keeper.owner && keeper.welcome == nil }, "an Owner's hub with no controllers: the Add card, nothing else")
await MainActor.run { keeper.reset() }
let oHub = ScriptedHub(["c1"])
await MainActor.run { keptRooms.value = [ControllerRecord(id: "c1", name: "c1", host: "x", cid: "0a", owner: true)] }
await keeper.run(hub: oHub.client, info: oHub.info(), hubId: "hubB", hubHost: "10.0.0.2", owner: true, phoneName: "Sam")
await keeper.run(hub: oHub.client, info: oHub.info(), hubId: "hubB", hubHost: "10.0.0.2", owner: true, phoneName: "Sam")
check(wd.stringArray(forKey: "hub.told.hubB") == ["c1"] && oHub.sent("/api/have") == 1, "an Owner's key told to the hub once, and kept for that hub")
check(keptRooms.value.map(\.id) == ["c1"] && oHub.sent("/api/join") == 0, "nothing joined for a held key")
// The record a joined room is kept as: in, not waiting, viaHub; a waiting one keeps its code.
let joinedRec = ControllerRecord(adopting: fakeHello("c9", boot: "", net: "thread"), host: "10.0.0.2/c/c9", paired: Paired(cid: Data([1, 2]), key: fkey, owner: false, topic: "t", viaHub: true))
check(joinedRec.viaHub == true && joinedRec.waiting == nil && joinedRec.code == nil && joinedRec.topic == "t" && joinedRec.cid == "0102" && joinedRec.onHub, "a room from the hub: in, viaHub")
let waitRec = ControllerRecord(adopting: fakeHello("c9", boot: "", net: nil), host: "h", paired: Paired(cid: Data([1]), key: fkey, owner: false, waiting: true))
check(waitRec.waiting == true && waitRec.code?.count == 4 && waitRec.viaHub == nil && waitRec.topic == nil, "a request to join: waiting, its code, not viaHub")
// Words for letting people in (the glossary's "let in").
check([TiltWords.letIn, TiltWords.waitingToBeLetIn, TiltWords.howYouAreLetIn, TiltWords.noOwnerToLetIn, TiltWords.joinNoticeBody, TiltWords.sameCode, TiltWords.rooms, TiltWords.changeRole,
       TiltWords.asksToJoin("Kim"), TiltWords.roomGone("Den")].allSatisfy { !$0.lowercased().contains("approv") && !$0.isEmpty }, "never \"approve\"")
check(TiltWords.asksToJoin("Kim") == "Kim asks to join" && TiltWords.roomGone("Den").hasPrefix("Den is no longer on this iPhone"), "the names go in")
check(TiltWords.controllerPeopleFooter(owner: true).hasSuffix("change their role.") && !TiltWords.controllerPeopleFooter(owner: false).contains("Swipe") &&
      TiltWords.controllerPeopleFooter(owner: false).contains("Ask to Join on the Tilt Hub"), "a controller's People footer: people join through the hub")
check(TiltWords.hubPeopleFooter(owner: true).contains("role and rooms") && !TiltWords.hubPeopleFooter(owner: false).contains("Swipe"), "the hub's People footer")
// Share Tilt and Let Someone In (#301): the steps say how someone gets in, so the Owner footers no longer do.
let storeLink = URL(string: TiltWords.appStoreLink)
check(TiltWords.appStoreLink == "https://apps.apple.com/app/id6837874705" && storeLink?.scheme == "https" && storeLink?.host == "apps.apple.com" &&
      storeLink?.pathComponents == ["/", "app", "id6837874705"], "the App Store link: https, apps.apple.com, no country in the path")
check(TiltWords.shareMessage.count < 120 && !TiltWords.shareMessage.contains("http") && !TiltWords.shareMessage.contains("apps.apple"), "the share message is short and has no link (the share sheet adds it)")
let steps = TiltWords.letSomeoneIn
check(steps.count == 4 && steps[0].contains("Share Tilt") && steps[2].contains("Ask to Join") && steps[3].contains(TiltWords.letIn), "Let Someone In: four steps, Ask to Join, then Let In (\(steps))")
check(!([TiltWords.shareMessage] + steps).contains { $0.lowercased().contains("invite") }, "never \"invite\": sharing the app lets nobody in")
check(![TiltWords.controllerPeopleFooter(owner: true), TiltWords.hubPeopleFooter(owner: true)].contains { $0.contains("To add someone") }, "the Owner footers leave the steps to Let Someone In")
check([TiltWords.controllerPeopleFooter(owner: false), TiltWords.hubPeopleFooter(owner: false)].allSatisfy { $0.contains("Ask to Join") && $0.contains("owner") }, "a Guest still reads how someone joins")
// The slow channel is the real one, with its own longer wait (an address that is not one fails before sending).
check(await thrown { try await Secure.slowSend("not a host", "/x", nil) } == "That address is not valid.", "the slow channel sends as the normal one does")

// The Let In sheet (HubLetIn).
let members = sh.info().c
let asker = PhoneKey(cid: "bb", name: "Kim", owner: 0, me: 0, wait: 1, code: "1234")
var li = HubLetIn(person: asker, controllers: members)
check(li.role == nil && !li.canGo && !li.changing && li.rooms.allSatisfy(\.ticked) && li.rooms.count == 3 && li.roleLine == nil, "a request: nothing picked, Let In off, every room ticked")
li.role = .guest
check(li.canGo && li.showsRooms && li.access == .all && li.roleLine == TiltWords.hubRole(owner: false), "a Guest: the rooms show, all ticked is all")
li.rooms[0].ticked = false
check(li.access == .only(["c2", "c3"]), "one unticked: the other two")
for i in li.rooms.indices { li.rooms[i].ticked = false }
check(!li.canGo, "none ticked: Let In off")
li.role = .owner
check(li.canGo && !li.showsRooms, "an Owner: no rooms to pick")
let lhub = ScriptedHub([])
try await li.go(on: lhub.client)
li.role = .guest; li.rooms[1].ticked = true
try await li.go(on: lhub.client)
check(lhub.log == ["/api/approve?cid=bb&ok=1&owner=1&all=1", "/api/approve?cid=bb&ok=1&owner=0&ids=c2"], "Let In sends the role and the rooms in one command (\(lhub.log))")
check(HubLetIn(person: asker, controllers: []).role == nil && { var e = HubLetIn(person: asker, controllers: []); e.role = .guest; return e.canGo && !e.showsRooms }(),
      "a hub with no controllers yet: a Guest can still be let in")
let guestIn = PhoneKey(cid: "cc", name: "Lee", owner: 0, me: 0, wait: 0, code: "", all: 0, ids: ["c1"])
var ch = HubLetIn(person: guestIn, controllers: members)
check(ch.changing && ch.role == .guest && ch.rooms.map(\.ticked) == [true, false, false], "someone in: their role and rooms as they are")
let chub = ScriptedHub([])
try await ch.go(on: chub.client)
check(chub.log.isEmpty, "nothing changed: nothing sent")
ch.rooms[1].ticked = true
try await ch.go(on: chub.client)
ch.role = .owner
try await ch.go(on: chub.client)
check(chub.log == ["/api/access?cid=cc&ids=c1,c2", "/api/makeowner?cid=cc&on=1"], "rooms changed: access; made an Owner: makeowner only (\(chub.log))")
let ownerIn = PhoneKey(cid: "dd", name: "Max", owner: 1, me: 0, wait: 0, code: "", all: 1)
var mk = HubLetIn(person: ownerIn, controllers: members); mk.role = .guest; mk.rooms[2].ticked = false
let mhub = ScriptedHub([])
try await mk.go(on: mhub.client)
check(mhub.log == ["/api/makeowner?cid=dd&on=0", "/api/access?cid=dd&ids=c1,c2"], "an Owner made a Guest with fewer rooms: both")
var none = HubLetIn(person: asker, controllers: members); try await none.go(on: mhub.client); none.role = nil
check(mhub.log.count == 2, "nothing picked: nothing sent")

// The demo hub answers the new commands.
let demoHub = HubClient.make(host: Demo.host, cid: Data(), key: SymmetricKey(size: .bits256))
await DemoHub.shared.addAsk(cid: "k1", name: "Kim", code: "1234")
try await demoHub.letIn(cid: "k1", owner: false, access: .only([Demo.id]))
let kim = (try await demoHub.people()).first { $0.cid == "k1" }
check(kim?.wait == 0 && kim?.owner == 0 && kim?.access == .only([Demo.id]), "the demo hub: let in as a Guest with one room")
try await demoHub.access(cid: "k1", .all)
check((try await demoHub.people()).first { $0.cid == "k1" }?.access == .all, "the demo hub: rooms changed")
try await demoHub.makeOwner(cid: "k1", true)
check((try await demoHub.people()).first { $0.cid == "k1" }?.owner == 1, "the demo hub: made an Owner")
let dRefused = [await thrown { try await demoHub.access(cid: "k1", .only(["x"])) }, await thrown { try await demoHub.access(cid: "zz", .all) },
                await thrown { try await demoHub.makeOwner(cid: "zz", true) }]
check(dRefused == ["An owner can use every room", "No such phone", "No such phone"], "the demo hub refuses as the hub does")
let (djst, djd) = try await demoHub.join(controller: Demo.id, body: Data(#"{"pub":"P"}"#.utf8))
check(djst == 409 && String(decoding: djd, as: UTF8.self).contains("access"), "the demo hub: its room is the demo room already")
try await demoHub.have(controller: Demo.id, cid: "demo")
await DemoHub.shared.addAsk(cid: "k2", name: "Jo", code: "4321")
try await demoHub.decline(cid: "k2")
let k2Gone = (try await demoHub.people()).contains { $0.cid == "k2" } == false
let k1Declined = await thrown { try await demoHub.decline(cid: "k1") }
check(k2Gone && k1Declined == "No such phone", "the demo hub: have, and decline only one that waits")

// ---- pull to refresh (Shared/PollGate.swift): a pull ends a poll loop's wait and holds the spinner until the answer
@MainActor final class FakePoll {
    let gate = PollGate()
    var asks = 0
    var answerAfter: Duration? = .milliseconds(150)          // nil: never answers
    var task: Task<Void, Never>?
    func start(gap: Duration) {
        gate.begin()
        task = Task {
            while !Task.isCancelled {
                asks += 1
                try? await Task.sleep(for: answerAfter ?? .seconds(60))
                gate.answered()
                await gate.wait(gap)
            }
            gate.end()
        }
    }
}
@MainActor func timed(_ what: () async -> Void) async -> Duration { let t = ContinuousClock.now; await what(); return ContinuousClock.now - t }
@MainActor func pollGateTests() async {
    let ms = { (n: Int) in Duration.milliseconds(n) }
    let g = PollGate(); g.begin()
    let w = Task { await timed { await g.wait(.seconds(5)) } }
    try? await Task.sleep(for: ms(50))
    Task { await g.now(limit: ms(300)) }
    let woke = await w.value
    check(woke < ms(1000), "a 5 s wait ends in under 1 s once a pull comes (\(woke))")

    // Upper limits are loose: a busy CI runner is slow, and every wrong answer here takes 2 s or more.
    let full = await timed { await PollGate().wait(ms(300)) }
    check(full >= ms(300) && full < ms(1000), "a wait with no pull lasts its full gap: the poll rate is unchanged (\(full))")

    let loop = FakePoll(); loop.start(gap: .seconds(5))
    try? await Task.sleep(for: ms(300))                      // first ask answered, now in its 5 s wait
    let held = await timed { await loop.gate.now(limit: .seconds(2)) }
    check(loop.asks == 2 && held >= ms(140) && held < ms(1000), "a pull asks at once and returns when that answer is in, not before (\(held))")
    try? await Task.sleep(for: ms(250))
    let before = loop.asks
    async let a: Void = loop.gate.now(limit: .seconds(2))
    async let b: Void = loop.gate.now(limit: .seconds(2))
    _ = await (a, b)
    try? await Task.sleep(for: ms(300))
    check(loop.asks == before + 1, "two pulls at the same moment share one ask (\(loop.asks - before))")
    loop.task?.cancel()

    let mute = FakePoll(); mute.answerAfter = nil; mute.start(gap: .seconds(5))
    try? await Task.sleep(for: ms(50))
    let capped = await timed { await mute.gate.now(limit: ms(300)) }
    check(capped >= ms(290) && capped < ms(1000), "a loop that never answers: the pull returns at its limit, not later (\(capped))")
    mute.task?.cancel()

    let none = await timed { await PollGate().now(limit: .seconds(2)) }
    check(none < ms(500), "no loop running: a pull returns at once (\(none))")
    let ended = FakePoll(); ended.start(gap: ms(50)); ended.task?.cancel()
    try? await Task.sleep(for: ms(400))
    let after = await timed { await ended.gate.now(limit: .seconds(2)) }
    check(after < ms(500), "a loop that stopped: a pull returns at once (\(after))")

    let g2 = PollGate(); g2.begin(); g2.answered()            // a pull after the answer, before the loop's wait began
    let p2 = Task { await g2.now(limit: .seconds(2)) }
    await Task.yield()
    let skipped = await timed { await g2.wait(.seconds(5)) }
    g2.answered(); await p2.value
    check(skipped < ms(50), "a pull between the answer and the wait: the wait is skipped (\(skipped))")
}
await pollGateTests()

// ---- one refresh for every page (Shared/Refresh.swift): every part at once, back by the limit
@MainActor final class Ran { var names: [String] = [] }
@MainActor func refreshTests() async {
    let ms = { (n: Int) in Duration.milliseconds(n) }
    let ran = Ran()
    let quick = await timed { await Refresh.all(limit: .seconds(2), parts: ["a", "b", "c"].map { n in { try? await Task.sleep(for: ms(300)); ran.names.append(n) } }) }
    // one after another would be 900 ms
    check(Set(ran.names) == ["a", "b", "c"] && quick < ms(700), "three quick parts: all ran, at the same time (\(quick))")
    let stuck = Ran()
    let capped = await timed { await Refresh.all(limit: ms(300), parts: [{ try? await Task.sleep(for: .seconds(30)); stuck.names.append("slow") }, { stuck.names.append("x") }, { stuck.names.append("y") }]) }
    check(capped >= ms(290) && capped < ms(1000) && stuck.names.sorted() == ["x", "y"], "one part that never ends: back at the limit, the quick parts ran (\(capped))")
    check(await timed { await Refresh.all(parts: []) } < ms(500), "nothing to refresh: back at once")
    check(Refresh.limit == .seconds(4), "the limit is 4 s: one ask through the hub (2.5 s) fits")
}
await refreshTests()

print("\(passed) passed, \(failures) failed")
exit(failures == 0 ? 0 : 1)
