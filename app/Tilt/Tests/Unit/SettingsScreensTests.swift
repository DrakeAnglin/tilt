// The logic of the settings screens: a controller's settings, the Tilt Hub page, Add, Settings, the integrations
// row, the developer page and blind setup. A Guest never gets an Owner's controls: one test per screen that has one.
import SwiftUI
import XCTest
@testable import Tilt

@MainActor
final class ControllerSettingsTests: XCTestCase {
    override func setUp() { Launch.current.startFresh() }
    private let me = Fixture.person("0000000000000001", "Me", owner: false, me: true)
    private let other = Fixture.person("00000000000000b2", "Sam", owner: true)

    func testAGuestGetsNoOwnersControls() async {
        let page = ControllerSettingsModel(controller: await Fixture.controller(owner: false))
        XCTAssertFalse(page.owner, "no General, Apple Home or Blinds sections, no Review of a request")
        XCTAssertFalse(page.canManage(other), "no Remove or Make Owner")
        XCTAssertFalse(page.canRename(other), "renames only themself")
        XCTAssertTrue(page.canRename(me))
        XCTAssertFalse(page.developerPage(devMode: true, developer: true), "the Developer page is the controller's owner-only commands")
    }
    func testAnOwnersControls() async {
        let page = ControllerSettingsModel(controller: await Fixture.controller(owner: true))
        XCTAssertTrue(page.owner)
        XCTAssertTrue(page.canManage(other))
        XCTAssertFalse(page.canManage(Fixture.person("x", "Me", owner: true, me: true)), "not on this iPhone itself")
        XCTAssertTrue(page.canRename(other))
        XCTAssertTrue(page.developerPage(devMode: true, developer: true))
        XCTAssertFalse(page.developerPage(devMode: false, developer: true))
        XCTAssertFalse(page.developerPage(devMode: true, developer: false))
        XCTAssertTrue(page.offersAppleHome, "the demo room is not in Apple Home")
        let onHub = await Fixture.controller(host: "10.0.0.2/c/c1")
        XCTAssertFalse(ControllerSettingsModel(controller: onHub).offersAppleHome, "on a hub, the hub is")
    }
    func testLoadReadsTheSettingsAndThePeople() async {
        let page = ControllerSettingsModel(controller: await Fixture.controller())
        await page.load()
        XCTAssertEqual(page.cfg?.name, "Living Room (Demo)")
        XCTAssertEqual(page.name, "Living Room (Demo)")
        XCTAssertEqual(page.phones.count, 1)
        XCTAssertNil(page.problem)
    }
    func testAFailedLoadSaysWhyAndACanceledOneTriesOnce() async {
        let t = Recorder()
        let page = ControllerSettingsModel(controller: await Fixture.controller(t))
        page.retryAfter = .milliseconds(1)
        await t.refuse(Api.config, "Unreachable.")
        await page.load()
        XCTAssertEqual(page.problem, "Unreachable.")
        let canceled = Recorder(inner: Canceling())
        let p2 = ControllerSettingsModel(controller: await Fixture.controller(canceled, read: false))
        p2.retryAfter = .milliseconds(1)
        await p2.load()
        XCTAssertNil(p2.problem, "a canceled read is no fault")
        let tries = await canceled.sent(Api.config).count
        XCTAssertEqual(tries, 2, "one more try")
    }
    func testBlindNotes() async {
        let t = Recorder()
        await t.answer(Api.state, #"{"v":"2.2.0","name":"R","batt":{"v":3.9,"pct":80,"st":"battery","low":0},"closeUp":1,"sync":0,"mv":-1,"b":[{"name":"A","hid":0,"pres":1,"seen":1,"cal":1,"tilt":0,"tgt":0,"mov":0,"q":0,"fav":0,"ang":0,"last":"ok"},{"name":"B","hid":0,"pres":0,"seen":1,"cal":0,"mov":0,"q":0,"fav":0,"last":""},{"name":"C","hid":0,"pres":1,"seen":1,"cal":0,"mov":0,"q":0,"fav":0,"last":""}]}"#)
        let page = ControllerSettingsModel(controller: await Fixture.controller(t))
        let b = ControllerConfig.Blind(name: "A", hid: 0, speed: 100, fav: 0)
        XCTAssertEqual(page.blindNote(0, b), "Port 1")
        XCTAssertEqual(page.blindNote(1, b), "Port 2 · nothing plugged in")
        XCTAssertEqual(page.blindNote(2, b), "Port 3 · Setup required")
        XCTAssertTrue(page.blindNeedsSetup(2))
        XCTAssertEqual(page.blindNote(0, ControllerConfig.Blind(name: "A", hid: 1, speed: 100, fav: 0)), "Port 1 · hidden")
        XCTAssertFalse(page.blindNeedsSetup(9))
    }
    /// A board with Port 1 only (#386): the Blinds list has one row, for Port 1, by its own number.
    func testTheBlindsListShowsOnlyThePortsTheBoardHas() async {
        let t = Recorder()
        await t.answer(Api.config, #"{"name":"R","ports":3,"there":1,"closeUp":1,"sync":0,"tzn":"","b":[{"name":"A","hid":0,"speed":100,"fav":0},{"name":"B","hid":0,"speed":100,"fav":0},{"name":"C","hid":0,"speed":100,"fav":0}]}"#)
        let c = await Fixture.controller(t)
        let page = ControllerSettingsModel(controller: c)
        await page.load()
        XCTAssertEqual(page.cfg?.blindRows.map(\.port), [0])
        XCTAssertEqual(page.cfg?.blindRows.first?.blind.name, "A")
        let all = Fixture.decode(ControllerConfig.self, #"{"name":"R","closeUp":1,"sync":0,"tzn":"","b":[{"name":"A","hid":0,"speed":100,"fav":0},{"name":"B","hid":1,"speed":100,"fav":0}]}"#)
        XCTAssertEqual(all.blindRows.map(\.port), [0, 1], "firmware that does not say: every Port, a hidden one too")
    }
    func testTheNameStopsAtWhatTheControllerKeepsAndAnEmptyOneIsNotSent() async {
        let t = Recorder()
        let page = ControllerSettingsModel(controller: await Fixture.controller(t))
        await page.load()
        page.name = String(repeating: "x", count: 200)
        page.limitName()
        XCTAssertLessThanOrEqual(page.name.utf8.count, NameRule.controllerBytes)
        page.name = "   "
        page.submitName()
        XCTAssertEqual(page.name, "Living Room (Demo)")
        page.name = "Den"
        page.submitName()
        await eventually("sent") { await !t.sent("/api/set").isEmpty }
        await eventually("read back") { page.cfg?.name == "Den" }
    }
    func testWhatEachControlSends() async {
        let t = Recorder()
        let page = ControllerSettingsModel(controller: await Fixture.controller(t))
        await page.change { try await $0.setFollow(true) }
        await page.setRole(other, owner: false)
        await page.rename(other, to: "  Sammy ", model: AppModel())
        await page.rename(other, to: "   ", model: AppModel())
        await page.revoke(other)
        let sent = await t.sent
        XCTAssertTrue(sent.contains(Api.makeOwner(cid: other.cid, false)))
        XCTAssertTrue(sent.contains(Api.rename(cid: other.cid, to: "Sammy")))
        XCTAssertEqual(sent.filter { $0.hasPrefix("/api/keyname") }.count, 1, "an empty name is not sent")
        XCTAssertTrue(sent.contains(Api.revoke(cid: other.cid)))
        XCTAssertNil(page.problem)
        for path in ["/api/set", "/api/makeowner", "/api/keyname", "/api/revoke"] { await t.refuse(path, "Refused: \(path)") }
        await page.change { try await $0.setFollow(false) }; XCTAssertEqual(page.problem, "Refused: /api/set")
        await page.setRole(other, owner: true); XCTAssertEqual(page.problem, "Refused: /api/makeowner")
        await page.rename(other, to: "Sam", model: AppModel()); XCTAssertEqual(page.problem, "Refused: /api/keyname")
        await page.revoke(other); XCTAssertEqual(page.problem, "Refused: /api/revoke")
    }
    func testRenamingThisIPhoneRenamesItEverywhere() async {
        let t = Recorder()
        let page = ControllerSettingsModel(controller: await Fixture.controller(t))
        let model = AppModel()
        await page.rename(me, to: "Pat", model: model)
        XCTAssertEqual(AppModel.myName, "Pat")
    }
    func testRemoveResetsOnlyForAnOwner() async {
        let model = AppModel()
        let t = Recorder(), c = await Fixture.controller(t)
        model.controllers = [c]
        let removed = await ControllerSettingsModel(controller: c).remove(reset: true, from: model)
        XCTAssertTrue(removed)
        XCTAssertTrue(model.controllers.isEmpty)
        let reset = await t.sent(Api.revokeAll)
        XCTAssertEqual(reset.count, 1)
        let g = Recorder(), guest = await Fixture.controller(g, owner: false)
        model.controllers = [guest]
        let guestRemoved = await ControllerSettingsModel(controller: guest).remove(reset: true, from: model)
        XCTAssertTrue(guestRemoved)
        let none = await g.sent(Api.revokeAll)
        XCTAssertEqual(none, [], "a Guest cannot reset the controller")
    }
    func testAResetThatFailedKeepsTheController() async {
        let model = AppModel()
        let t = Recorder(), c = await Fixture.controller(t)
        await t.refuse("/api/revoke", "The controller did not answer.")      // Api.revokeAll is /api/revoke?cid=all
        model.controllers = [c]
        let page = ControllerSettingsModel(controller: c)
        let removed = await page.remove(reset: true, from: model)
        XCTAssertFalse(removed, "the screen stays open")
        XCTAssertEqual(page.problem, "The controller was not reset (The controller did not answer). It is still on this iPhone.")
        XCTAssertEqual(model.controllers.map(\.id), [c.id], "its key stays, so the reset can be tried again")
        let onlyHere = await page.remove(reset: false, from: model)
        XCTAssertTrue(onlyHere)
        XCTAssertTrue(model.controllers.isEmpty)
        let sent = await t.sent(Api.revokeAll)
        XCTAssertEqual(sent.count, 1, "Remove from This iPhone Only never resets")
    }
    func testTheAppleHomeCode() async throws {
        let t = Recorder()
        await t.answer(Api.homeOpen, #"{"ok":1,"code":"1234-567-8901","qr":"MT:Y.K90"}"#)
        let code = try await ControllerSettingsModel(controller: await Fixture.controller(t)).homeCode()
        XCTAssertEqual(code.code, "1234-567-8901")
        let demo = ControllerSettingsModel(controller: await Fixture.controller())
        do { _ = try await demo.homeCode(); XCTFail("the demo has none") } catch {}
    }
    func testOpenHomeShowsTheCodeOrSaysWhy() async {
        let t = Recorder()
        await t.answer(Api.homeOpen, #"{"ok":1,"code":"1234-567-8901","qr":"MT:Y.K90"}"#)
        let page = ControllerSettingsModel(controller: await Fixture.controller(t))
        let shown = await page.openHome(showCode: true) { _, show, code in XCTAssertTrue(show); return try await code() }
        XCTAssertEqual(shown?.code, "1234-567-8901")
        XCTAssertFalse(page.opening)
        let added = await page.openHome(showCode: false) { _, _, _ in nil }
        XCTAssertNil(added, "Apple's screen did it")
        XCTAssertNotNil(page.cfg, "read again afterwards")
        let failed = await page.openHome(showCode: true) { _, _, code in try await code() }
        XCTAssertNil(failed)
        XCTAssertNotNil(page.problem, "the demo room has no code")
    }
    func testTheScreensLayOut() async {
        let model = AppModel()
        for owner in [true, false] {
            let c = await Fixture.controller(owner: owner)
            model.controllers = [c]
            await Fixture.render(NavigationStack { ControllerSettingsView(controller: c) }.environment(model).environment(HubWatch.shared), settle: 1)
        }
        let c = await Fixture.controller()
        await Fixture.render(NavigationStack { BlindSettingsView(controller: c, index: 0, blind: .init(name: "Left", hid: 0, speed: 100, fav: 0)) {} })
        await Fixture.render(HomeSheet(info: HomeSetup.Code(code: "1234-567-8901", qr: "MT:Y.K90")))
        await Fixture.render(HomeSheet(info: HomeSetup.Code(code: "1234-567-8901", qr: "MT:Y.K90", hub: true, inHome: true)))
    }
}

/// A transport whose answers never come: every call is canceled.
actor Canceling: ControllerTransport {
    nonisolated var host: String { "canceled" }
    func move(to host: String) {}
    func call(_ command: String) async throws -> Data { throw CancellationError() }
}

@MainActor
final class HubPageTests: XCTestCase {
    private let me = Fixture.person("m", "Me", owner: true, me: true)
    private let ask = Fixture.person("a", "Ann", wait: true, code: "1234")
    private let sam = Fixture.person("s", "Sam", owner: false)

    func testAGuestOfTheHubGetsNoOwnersControls() {
        let page = HubPage(isOwner: false, inHome: false, inAlexa: true, people: [me, ask, sam])
        XCTAssertFalse(page.letsIn(ask), "no Let In or Decline")
        XCTAssertFalse(page.canManage(sam), "no Remove or Change Role")
        XCTAssertFalse(page.homeCodeInstead, "no Apple Home code")
        XCTAssertFalse(page.anotherAlexaHome, "no second Alexa home")
        XCTAssertFalse(page.soleOwner, "not an owner at all: leaving is plain")
        XCTAssertEqual(page.integrationsFooter, "To take the hub out of one, remove it in that app.")
    }
    func testAnOwnersControls() {
        let page = HubPage(isOwner: true, inHome: false, inAlexa: true, people: [me, ask, sam])
        XCTAssertTrue(page.letsIn(ask)); XCTAssertFalse(page.letsIn(sam))
        XCTAssertTrue(page.canManage(sam)); XCTAssertFalse(page.canManage(me)); XCTAssertFalse(page.canManage(ask))
        XCTAssertTrue(page.homeCodeInstead); XCTAssertTrue(page.anotherAlexaHome)
        XCTAssertTrue(page.soleOwner)
        XCTAssertEqual(page.integrationsFooter, "Use one or both: they work side by side. To take the hub out of one, remove it in that app.")
        let two = HubPage(isOwner: true, inHome: true, inAlexa: true, people: [me, Fixture.person("o", "Olu", owner: true)])
        XCTAssertFalse(two.soleOwner)
        XCTAssertFalse(two.homeCodeInstead)
        XCTAssertEqual(two.integrationsFooter, "To take the hub out of one, remove it in that app.")
    }
    func testWords() {
        XCTAssertEqual(HubPage.role(ask), "Asks to join"); XCTAssertEqual(HubPage.role(me), "Owner"); XCTAssertEqual(HubPage.role(sam), "Guest")
        XCTAssertEqual(HubPage.signal(-50), "-50 dBm (strong)"); XCTAssertEqual(HubPage.signal(-70), "-70 dBm (good)")
        XCTAssertEqual(HubPage.signal(-80), "-80 dBm (weak)"); XCTAssertEqual(HubPage.signal(-90), "-90 dBm (very weak)")
        XCTAssertEqual(HubPage.span(120), "2 min"); XCTAssertEqual(HubPage.span(7200), "2 h"); XCTAssertEqual(HubPage.span(200_000), "2 d")
        XCTAssertEqual(HubPage.words(.downloading), "Downloading…")
        XCTAssertEqual(HubPage.words(.sending), "Sending it to the Tilt Hub…")
        XCTAssertEqual(HubPage.words(.restarting), "The Tilt Hub is restarting…")
        XCTAssertNil(HubPage.words(.done))
    }
    func testTheCodes() async throws {
        let t = Recorder(inner: DemoHub())
        await t.answer(HubApi.homeCode, #"{"ok":1,"code":"1111-222-3333","qr":"MT:1"}"#)
        await t.answer(HubApi.shareCode, #"{"ok":1,"code":"4444-555-6666","qr":"MT:2","mins":10,"first":1}"#)
        let home = try await HubPage.homeCode(HubClient(transport: t), inHome: true)
        XCTAssertEqual(home.code, "1111-222-3333"); XCTAssertTrue(home.hub); XCTAssertTrue(home.inHome)
        let alexa = try await HubPage.alexaCode(HubClient(transport: t))
        XCTAssertEqual(alexa.code, "4444-555-6666"); XCTAssertEqual(alexa.mins, 10); XCTAssertTrue(alexa.first)
        XCTAssertEqual(alexa.id, "4444-555-6666")
    }
    func testThePageFromTheHub() {
        let page = HubPage(hub: HubWatch.shared)
        XCTAssertEqual(page.isOwner, HubWatch.shared.isOwner)
    }
    func testTheScreensLayOut() async {
        for owner in [true, false] {
            await Fixture.render(List { IntegrationRow(icon: "homekit", tint: .orange, name: "Apple Home", detail: "d", added: false, busy: false, canAdd: owner) {} })
        }
        await Fixture.render(AlexaSheet(info: AlexaCode(code: "1234-567", mins: 15, first: false)))
        await Fixture.render(AlexaSheet(info: AlexaCode(code: "1234-567", mins: 15, first: true)))
    }
}

@MainActor
final class SmallScreensTests: XCTestCase {
    override func setUp() { Launch.current.startFresh() }

    /// The Tilt Hub page with a hub this iPhone owns (the demo hub), laid out at once: its tasks would ask for Home
    /// access.
    func testTheHubPageLaysOut() async {
        Launch.current.startFresh()
        let rec = HubRecord(id: "demohub", host: Demo.host, cid: "00000000000000aa", owner: true)
        Keychain.save(HubWatch.recordKey, try! JSONEncoder().encode(rec))
        Keychain.save("hub-demohub", Data(repeating: 1, count: 32))
        defer { Keychain.delete(HubWatch.recordKey); Keychain.delete("hub-demohub") }
        await DemoHub.shared.addAsk(cid: "00000000000000a5", name: "Ann", code: "1234")
        let hub = HubWatch()
        await hub.refresh()
        XCTAssertNotNil(hub.info)
        let model = AppModel()
        model.controllers = [await Fixture.controller(id: Demo.id)]
        Fixture.renderNow(NavigationStack { HubView() }.environment(model).environment(hub))
        Fixture.renderNow(NavigationStack { HubView() }.environment(model).environment(HubWatch.shared))
    }
    func testTheIntegrationsAddButtonIsAnOwners() {
        func row(added: Bool = false, busy: Bool = false, canAdd: Bool) -> IntegrationRow.Trailing {
            IntegrationRow(icon: "", tint: .orange, name: "", detail: "", added: added, busy: busy, canAdd: canAdd) {}.trailing
        }
        XCTAssertEqual(row(canAdd: false), .notAdded, "a Guest has no Add button")
        XCTAssertEqual(row(canAdd: true), .add)
        XCTAssertEqual(row(added: true, canAdd: true), .added)
        XCTAssertEqual(row(busy: true, canAdd: true), .busy)
        XCTAssertEqual(AlexaSheet.spoken("12-34"), "1 2 3 4")
        XCTAssertEqual(AlexaSheet.steps(first: true).count, 5)
        XCTAssertNotEqual(AlexaSheet.steps(first: true).last, AlexaSheet.steps(first: false).last)
    }
    func testAddOnlyLetsTheHubsOwnerAddControllers() {
        XCTAssertEqual(AddDevice.hubLine(status: .connected, owner: false, answering: true).text, "Only the hub's owner can add controllers")
        XCTAssertEqual(AddDevice.hubLine(status: .connected, owner: true, answering: true).text, "Connected to your Tilt Hub")
        XCTAssertEqual(AddDevice.hubLine(status: .connected, owner: true, answering: false).tone, .warning)
        XCTAssertEqual(AddDevice.hubLine(status: .waiting, owner: false, answering: nil).text, "Waiting for the hub's owner to let you in")
        XCTAssertEqual(AddDevice.hubLine(status: .newHub, owner: false, answering: nil).text, "Connect to the Tilt Hub first, on the Blinds page")
        XCTAssertEqual(AddDevice.hubLine(status: .someoneElses, owner: false, answering: nil).symbol, "point.3.connected.trianglepath.dotted")
        XCTAssertEqual(AddDevice.hubLine(status: .none, owner: false, answering: nil).tone, .quiet)
        XCTAssertTrue(AddDevice.offersDemo(hasDemo: false, hub: nil))
        XCTAssertFalse(AddDevice.offersDemo(hasDemo: true, hub: nil))
        XCTAssertFalse(AddDevice.offersDemo(hasDemo: false, hub: HubRecord(id: "h", host: "x", cid: "c", owner: true)))
    }
    func testAddListsOnlyNewControllersTheHubHasHeardFrom() async {
        let mine = await Fixture.controller(id: "mine")
        let found = [FoundController(id: "mine", name: "A", host: "10.0.0.5", owned: true),
                     FoundController(id: "wifi", name: "B", host: "10.0.0.6", owned: true),
                     FoundController(id: "live", name: "C", host: "10.0.0.2/c/live", owned: true),
                     FoundController(id: "quiet", name: "D", host: "10.0.0.2/c/quiet", owned: true)]
        let info = Fixture.decode(HubInfo.self, #"{"fw":"0.3.5","up":1,"ip":"10.0.0.2","wifi":-50,"ch":15,"new":[],"c":[{"id":"live","name":"C","fw":"2.2.0","key":2,"seenS":5,"pct":80,"low":0,"rssi":-50,"lqi":3,"ota":0,"otaPct":0,"own":1},{"id":"quiet","name":"D","fw":"2.2.0","key":2,"seenS":-1,"pct":80,"low":0,"rssi":-50,"lqi":3,"ota":0,"otaPct":0,"own":1}]}"#)
        XCTAssertEqual(AddDevice.fresh(found, mine: [mine], hub: info).map(\.id), ["wifi", "live"])
        XCTAssertEqual(AddDevice.fresh(found, mine: [], hub: nil).map(\.id), ["mine", "wifi"])
    }
    func testSettingsWords() async {
        let guest = await Fixture.controller(owner: false)
        XCTAssertTrue(SettingsPage.deviceLine(guest).hasPrefix("Guest"))
        let owner = await Fixture.controller(owner: true)
        owner.online = true
        XCTAssertEqual(SettingsPage.deviceLine(owner), "Owner")
        owner.online = false
        XCTAssertEqual(SettingsPage.deviceLine(owner), "Owner · unreachable")
        XCTAssertEqual(SettingsPage.cloudWord(nil), "Checking…"); XCTAssertEqual(SettingsPage.cloudWord(true), "On"); XCTAssertEqual(SettingsPage.cloudWord(false), "Off")
        XCTAssertTrue(SettingsPage.phoneFooter(false).hasPrefix("Sign in to iCloud"))
        XCTAssertTrue(SettingsPage.phoneFooter(true).hasPrefix("Your display name"))
    }
    func testTheDevicePickedAfterAChange() {
        let hub = SettingsPage.hubTag
        XCTAssertEqual(SettingsPage.afterHubChange(hub, hubIn: false, ids: ["a"], wide: true), "a")
        XCTAssertNil(SettingsPage.afterHubChange(hub, hubIn: false, ids: ["a"], wide: false))
        XCTAssertEqual(SettingsPage.afterHubChange(hub, hubIn: true, ids: ["a"], wide: true), hub)
        XCTAssertEqual(SettingsPage.afterHubChange("b", hubIn: false, ids: ["a"], wide: true), "b", "only the hub's page goes")
        XCTAssertEqual(SettingsPage.afterListChange("b", ids: ["a"], wide: true), "a")
        XCTAssertNil(SettingsPage.afterListChange("b", ids: ["a"], wide: false))
        XCTAssertEqual(SettingsPage.afterListChange("a", ids: ["a"], wide: false), "a")
        XCTAssertEqual(SettingsPage.afterListChange(hub, ids: [], wide: true), hub)
    }
    func testDeveloperReadings() {
        let d = DevInfo(["pwr": ["rest": 3.91], "p": [["ang": 12.5, "sig": "pwm"]], "sys": ["fw": "2.2.0"], "gone": NSNull()])
        XCTAssertEqual(d.num("pwr.rest"), 3.91)
        XCTAssertEqual(d.formatted("pwr.rest", "%.2f V"), "3.91 V")
        XCTAssertEqual(d.formatted("pwr.vin", "%.2f V"), "—")
        XCTAssertEqual(d.num("p.0.ang"), 12.5)
        XCTAssertNil(d.value("p.3.ang"), "no such Port")
        XCTAssertEqual(d.str("p.0.sig"), "pwm")
        XCTAssertEqual(d.str("sys.fw"), "2.2.0")
        XCTAssertNil(d.value("gone"))
    }
    func testTheScreensLayOut() async {
        let model = AppModel()
        model.controllers = [await Fixture.controller(owner: true), await Fixture.controller(Recorder(), id: "c2", owner: false)]
        await Fixture.render(SettingsTab().environment(model).environment(HubWatch.shared), settle: 0.8)
        await Fixture.render(AddControllerSheet().environment(model).environment(HubWatch.shared).environment(Discovery()), settle: 0.8)
        let c = await Fixture.controller()
        await Fixture.render(NavigationStack { DeveloperView(controller: c) }, settle: 1)
    }
}

@MainActor
final class SetupWizardTests: XCTestCase {
    /// Port 3 of the demo room: it stands at 60, so the first move to Open really moves.
    private func wizard(_ t: Recorder) async -> SetupWizardModel {
        let m = SetupWizardModel(client: ControllerClient(transport: t), index: 2)
        m.pollEvery = .milliseconds(5)
        return m
    }
    func testThreeMarksThenTheWiringCheck() async {
        let t = Recorder()
        for _ in 0..<3 { await t.answer("/api/mark", #"{"ok":1}"#) }
        await t.answer(Api.dev, #"{"p":[{"sign":1},{"sign":1},{"sign":-1}]}"#)
        func state(_ mov: Int, _ last: String) -> String {
            let b = #"{"name":"R","hid":0,"pres":1,"seen":1,"cal":1,"tilt":0,"tgt":0,"mov":\#(mov),"q":0,"fav":0,"ang":0,"last":"\#(last)"}"#
            return #"{"v":"2.2.0","name":"R","batt":{"v":3.9,"pct":80,"st":"battery","low":0},"closeUp":1,"sync":0,"mv":-1,"b":[\#(b),\#(b),\#(b)]}"#
        }
        await t.answer(Api.state, state(1, ""), state(0, "reached open"))
        let m = await wizard(t)
        await m.mark(.up); await m.mark(.open); await m.mark(.down)
        XCTAssertNil(m.problem)
        XCTAssertEqual(m.setup.step, 3)
        await eventually("checked", seconds: 15) { !m.checking && (m.wiring != nil || m.problem != nil) }
        XCTAssertNil(m.problem)
        XCTAssertEqual(m.wiring, BlindSetup.WiringCheck.words(sign: -1))
        let go = await t.sent("/api/go")
        XCTAssertEqual(go, [Api.go(blind: 2, tilt: 0)], "the first move goes to Open")
        m.restart()
        XCTAssertEqual(m.setup.step, 0); XCTAssertNil(m.wiring)
    }
    func testAMarkThatFailsSaysWhy() async {
        let t = Recorder()
        await t.answer("/api/mark", #"{"ok":0,"err":"hold still"}"#)
        let m = await wizard(t)
        await m.mark(.up)
        XCTAssertNotNil(m.problem)
        XCTAssertEqual(m.setup.step, 0)
        XCTAssertFalse(m.busy)
        await t.refuse("/api/mark", "Unreachable.")
        await m.mark(.up)
        XCTAssertEqual(m.problem, "Unreachable.")
        m.back()
        XCTAssertNil(m.problem)
    }
    func testMarksThatDoNotFitTogetherStartOver() async {
        let t = Recorder()
        await t.answer("/api/mark", #"{"ok":1}"#, #"{"ok":1}"#, #"{"ok":1,"prob":"the marks are too close"}"#)
        let m = await wizard(t)
        await m.mark(.up); await m.mark(.open); await m.mark(.down)
        XCTAssertEqual(m.problem, "The marks are too close. Start again from step 1.")
        XCTAssertEqual(m.setup.step, 0)
        let clear = await t.sent(Api.mark(blind: 2, "clear"))
        XCTAssertEqual(clear.count, 1, "the controller forgets the marks")
    }
    func testAWiringCheckThatCannotMoveSaysWhy() async {
        let t = Recorder()
        await t.refuse("/api/go", "Not now.")
        let m = await wizard(t)
        await m.checkWiring()
        XCTAssertEqual(m.problem, "Not now.")
        XCTAssertFalse(m.checking)
    }
    func testTheScreenLaysOut() async {
        let c = await Fixture.controller()
        await Fixture.render(SetupWizard(controller: c, index: 0, name: "Left"), settle: 0.8)
        await Fixture.render(HoldButton(title: "Up", systemImage: "chevron.up", press: {}, release: {}))
    }
}
