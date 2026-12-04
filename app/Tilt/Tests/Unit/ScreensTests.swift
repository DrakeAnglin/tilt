// The screens laid out in each of their states, so every branch of what they show runs: a room's page and its
// cards, one blind's drawer, the waiting and recovery cards, the hub's cards on the Blinds page, the splash, and the
// first-launch and join sheets. The UI tests (Tests/UI) tap through the main flows on the demo room.
import Network
import SwiftUI
import XCTest
@testable import Tilt

@MainActor
final class ScreensTests: XCTestCase {
    override func setUp() { Launch.current.startFresh() }

    /// One blind in a state answer.
    private func blind(_ name: String, tilt: Double? = 0, cal: Int = 1, pres: Int = 1, seen: Int = 1, hid: Int = 0, mov: Int = 0, q: Int = 0,
                       last: String = "ok", there: Int? = nil) -> [String: Any] {
        var b: [String: Any] = ["name": name, "hid": hid, "pres": pres, "seen": seen, "cal": cal, "tgt": tilt ?? 0, "mov": mov, "q": q, "fav": 0,
                                "ang": 0, "last": last]
        if let tilt { b["tilt"] = tilt }
        if let there { b["there"] = there }
        return b
    }
    /// A controller whose state is these blinds (read once), on this phone as an Owner or a Guest.
    private func room(_ blinds: [[String: Any]], v: String = "2.2.0", mv: Int = -1, gentle: Int? = nil, st: String = "battery", pct: Int = 80,
                      src: Int? = nil, owner: Bool = true, online: Bool = true) async -> Controller {
        var batt: [String: Any] = ["v": 3.9, "pct": pct, "st": st, "low": pct < 5 ? 1 : 0]
        if let src { batt["src"] = src }
        var s: [String: Any] = ["v": v, "name": "Den", "batt": batt, "closeUp": 1, "sync": 0, "mv": mv, "b": blinds]
        if let gentle { s["gentle"] = gentle }
        let t = Recorder()
        await t.answer(Api.state, String(decoding: json(s), as: UTF8.self))
        let c = await Fixture.controller(t, owner: owner)
        c.online = online
        return c
    }
    private func model(_ c: [Controller], waiting: [Controller] = []) -> AppModel {
        let m = AppModel(hub: HubWatch(client: { _ in nil }))
        m.controllers = c
        m.waiting = waiting
        return m
    }
    private func show(_ view: some View, _ m: AppModel, hub: HubWatch? = nil, width: CGFloat = 400, settle: TimeInterval = 0.4) async {
        await Fixture.render(view.environment(m).environment(hub ?? HubWatch(client: { _ in nil })).environment(Discovery()), width: width, settle: settle)
    }

    func testARoomsPageInEachState() async {
        let demo = await Fixture.controller()
        demo.online = true
        demo.lastError = "The controller refused the command."
        let m = model([demo])
        await show(NavigationStack { RoomView(controller: demo) }, m)
        await show(RoomView(controller: demo, embedded: true, fitWidth: 700), m)
        // an old firmware, a hidden blind and two empty ports, one still moving
        let old = await room([blind("A", mov: 1), blind("B", hid: 1), blind("C", pres: 0), blind("D", pres: 0)], v: "2.1.0", mv: 0)
        XCTAssertTrue(old.needsUpdate)
        XCTAssertEqual(old.state?.roomBlinds.map(\.port), [0], "the hidden blind and the empty ports get no card")
        XCTAssertEqual(old.state?.emptyPorts, 2, "two empty ports")
        await show(NavigationStack { RoomView(controller: old) }, model([old]))
        // not read yet, and not answering
        let none = await Fixture.controller(read: false)
        await show(NavigationStack { RoomView(controller: none) }, model([none]))
        let away = await room([blind("A")], online: false)
        XCTAssertEqual(away.reach, .unreachable)
        await show(NavigationStack { RoomView(controller: away) }, model([away]))
    }

    /// A v3 board with its end section sawn off (#386): Ports 2 and 3 are not there, so one card and no empty-ports line.
    func testAOnePortRoomShowsOneCardAndNoEmptyPorts() async {
        let one = await room([blind("A"), blind("Blind 2", tilt: nil, cal: 0, pres: 0, there: 0), blind("Blind 3", tilt: nil, cal: 0, pres: 0, there: 0)], v: "2.3.1")
        XCTAssertEqual(one.state?.roomBlinds.map(\.port), [0], "one card, for Port 1")
        XCTAssertEqual(one.state?.emptyPorts, 0, "no \"2 empty ports\" line")
        XCTAssertEqual(one.state?.b.filter(\.listed).count, 1, "the widget and Siri list one blind too")
        await show(NavigationStack { RoomView(controller: one) }, model([one]))
    }

    func testABlindsDrawerInEachState() async {
        let r = await room([blind("Ready", tilt: 40), blind("Moving", mov: 1), blind("New", tilt: nil, cal: 0), blind("Empty", pres: 0, last: "blocked: no turn")])
        let m = model([r])
        for i in 0..<4 { await show(BlindSheet(controller: r, index: i), m) }
        await show(BlindSheet(controller: r, index: 9), m)                  // a port that is gone: still lays out
        let guest = await room([blind("New", tilt: nil, cal: 0)], owner: false)
        await show(BlindSheet(controller: guest, index: 0), model([guest]))
        await show(PositionButton(title: "Open", systemImage: "sun.max.fill") {}, m)
    }

    func testARoomCardInEachState() async {
        let ready = await room([blind("A", tilt: 30), blind("B", tilt: -100), blind("C"), blind("D")], st: "charging", src: 1)
        let notSetUp = await room([blind("A", tilt: nil, cal: 0)])
        let guestNotSetUp = await room([blind("A", tilt: nil, cal: 0)], owner: false)
        let nothing = await room([blind("A", pres: 0)], st: "charging", src: 2)
        let away = await room([blind("A")], st: "charging", src: 3, online: false)
        let gentle = await room([blind("A")], gentle: 1, pct: 3)
        let all = [ready, notSetUp, guestNotSetUp, nothing, away, gentle]
        let m = model(all)
        for c in all {
            await show(NavigationStack { RoomCard(controller: c, width: 360) }, m)
            await show(RoomCard(controller: c, compact: true, width: 200) {}, m)
        }
        await show(NavigationStack { BlindsTab() }, m)
        await show(NavigationStack { BlindsTab() }, m, width: 900)          // wide: rooms in a grid
        await show(MoveBar(controllers: [ready, gentle]), m)
    }

    func testWaitingCardsAndTheRecoverSheet() async {
        let waiting = await Fixture.controller(read: false)
        waiting.record.code = "1234"
        let denied = await Fixture.controller(id: "c2", read: false)
        denied.denied = true
        let m = model([], waiting: [waiting, denied])
        await show(WaitingCard(controller: waiting), m)
        await show(WaitingCard(controller: denied), m)
        await show(NavigationStack { BlindsTab() }, m)
        await show(RecoverSheet(id: "c1", host: "10.0.0.9", name: "Den"), m)
        await show(RecoverSheet(id: "c1", host: "10.0.0.9", name: "Den"), model([waiting]))      // in: done
        await show(FirmwareNotice(controller: waiting), m)
    }

    func testTheEmptyBlindsPageOffersTheDemo() async {
        let m = model([])
        await show(NavigationStack { BlindsTab() }, m)
        await show(NewControllerBanner(setUp: {}, notNow: {}), m)
    }

    func testTheHubCardsOnTheBlindsPage() async {
        let m = model([])
        let found = HubWatch(client: { _ in nil })
        found.found = .init(host: "10.0.0.2", id: "hub", owned: false)
        XCTAssertEqual(found.status, .newHub)
        await show(HubCard(), m, hub: found)
        found.found = .init(host: "10.0.0.2", id: "hub", owned: true)
        XCTAssertEqual(found.status, .someoneElses)
        await show(HubCard(), m, hub: found)
        await show(NavigationStack { BlindsTab() }, m, hub: found)
    }

    func testThePositionSheet() async {
        var moved: [Int] = []
        await show(PositionSheet(title: "Den", start: 42) { moved.append($0) }, model([]))
        XCTAssertTrue(moved.isEmpty, "nothing moves until Move is tapped")
    }

    func testTheBatteryPill() async {
        for (st, pct, src) in [("battery", 80, nil), ("battery", 10, nil), ("charging", 50, 1), ("charging", 50, 2), ("charging", 50, 0), ("charging", 3, nil)] as [(String, Int, Int?)] {
            await show(BatteryPill(battery: .init(v: 3.9, pct: pct, st: st, low: 0, src: src)), model([]))
        }
    }

    func testTheJoinAndWelcomeSheets() async {
        let t = Recorder()
        let c = await Fixture.controller(t)
        let ask = JoinAsk(controller: c, phone: Fixture.person("00000000000000b2", "Sam", wait: true, code: "4321"))
        var closed = 0
        await show(JoinSheet(ask: ask) { closed += 1 }, model([c]))
        // Wait for the answer itself, not for a clock: a slow CI runner took over 5 s (#347).
        await JoinSheet(ask: ask) { closed += 1 }.answer(false).value
        XCTAssertEqual(closed, 1, "the sheet closes once answered")
        let sent = await t.sent("/api/approve")
        XCTAssertEqual(sent.count, 1, "declined through the controller")
        await show(WelcomeSheet {}, model([]))
    }

    func testTheSplashOpensAndGoesAway() async {
        var gone = false
        await show(SplashView { gone = true }, model([]), settle: 2.2)
        XCTAssertTrue(gone, "nothing to wait for: it goes after about a second")
        for closed in [0.0, 0.5, 1.0] {
            XCTAssertNotNil(ImageRenderer(content: SplashSlats(closed: closed).frame(width: 200, height: 300)).uiImage)
        }
    }

    func testTheSkyAtNoonHasTheSun() {
        let noon = Calendar.current.date(bySettingHour: 12, minute: 30, second: 0, of: Date())!
        let look = Sky.look(at: noon)
        XCTAssertNotNil(look.sun, "the sun is up at noon")
        XCTAssertLessThan(look.sunWarm, 0.5, "and white, not orange")
        let night = Calendar.current.date(bySettingHour: 2, minute: 0, second: 0, of: Date())!
        XCTAssertNil(Sky.look(at: night).sun)
        XCTAssertNotNil(ImageRenderer(content: Canvas { ctx, size in Sky.draw(look, in: &ctx, rect: CGRect(origin: .zero, size: size)) }.frame(width: 60, height: 120)).uiImage)
        XCTAssertEqual(Greeting.text(noon), "Good afternoon")
        XCTAssertEqual(Greeting.text(night), "Good night")
    }

    func testTheAddSheetListsWhatItFound() async {
        let mine = await Fixture.controller(id: "c1")
        let m = model([mine])
        let d = Discovery()
        d.found = [FoundController(id: "c9", name: "Office", host: "10.0.0.7", owned: true), FoundController(id: "c8", name: "Hall", host: "10.0.0.8", owned: false)]
        await Fixture.render(AddControllerSheet().environment(m).environment(HubWatch(client: { _ in nil })).environment(d), settle: 0.5)
        for p in [JoinProgress.waiting(code: "1234"), .approved, .declined, .gone] {
            await show(Form { RequestSent(name: "Office", progress: p) {} }, m)
        }
    }

    func testDiscoveryStartsOnceAndTakesWhatBonjourFinds() async {
        let d = Discovery()
        d.startBrowser = { _ in }                   // nothing from the real Wi-Fi
        d.start()
        let b = d.browser
        XCTAssertNotNil(b)
        d.start()
        XCTAssertTrue(d.browser === b, "started once")
        d.found = [FoundController(id: "x", name: "X", host: "h", owned: true)]
        b?.browseResultsChangedHandler?([], [])
        await eventually("an empty answer empties the list") { d.found.isEmpty }
        d.stop()
        XCTAssertNil(d.browser)
    }

    func testTheHubWatchTakesWhatBonjourFinds() async {
        let hub = HubWatch(client: { _ in nil })
        hub.startBrowser = { _ in }                 // nothing from the real Wi-Fi
        hub.start()
        XCTAssertNotNil(hub.browser)
        hub.browser?.browseResultsChangedHandler?([], [])
        await settle()
        XCTAssertNil(hub.found, "no hub in the answer")
        hub.stop()
        XCTAssertNil(hub.browser)
    }
}
