// The phone's own notices (Tilt/BatteryAlerts.swift): low battery, "Tilt Hub is offline", requests to join, and
// which notice opens the join page. Posted to a list, not the notification center.
import CryptoKit
import UserNotifications
import XCTest
@testable import Tilt

@MainActor
final class NoticeTests: XCTestCase {
    private var log: NoticeLog!
    private let router = HubOffline.router
    private let keys = ["huboff.sent", "huboff.router", "huboff.first"]
    override func setUp() {
        Launch.current.startFresh()
        log = NoticeLog()
    }
    override func tearDown() {
        log.restore()
        HubOffline.router = router
        keys.forEach { UserDefaults.standard.removeObject(forKey: $0) }
    }

    func testALowBatteryIsToldOnceADay() {
        let low = BatteryReading(pct: 10, charging: false, tooLowToMove: false)
        BatteryAlerts.check(id: "c1", name: "Den", reading: low)
        BatteryAlerts.check(id: "c1", name: "Den", reading: low)
        XCTAssertEqual(log.posted.count, 1)
        XCTAssertEqual(log.posted.first?.content.title, "Den: battery low")
        XCTAssertEqual(log.posted.first?.content.body, "The battery is at 10%. Plug in the charging cable soon.")
        XCTAssertNotNil(PhoneNotifier().lastSent(BatteryNotices.key(id: "c1")))
        BatteryAlerts.forget(id: "c1")
        XCTAssertNil(PhoneNotifier().lastSent(BatteryNotices.key(id: "c1")), "a removed controller starts fresh")
        BatteryAlerts.check(id: "c1", name: "Den", reading: low)
        XCTAssertEqual(log.posted.count, 2)
    }
    func testTheTestNoticeComesInFiveSeconds() throws {
        BatteryAlerts.test(name: "Den")
        XCTAssertEqual(log.asked, 1)
        let n = try XCTUnwrap(log.posted.first)
        XCTAssertEqual(n.identifier, "lowbatt.test")
        XCTAssertTrue(n.content.body.hasSuffix("(This is a test.)"))
        XCTAssertEqual((n.trigger as? UNTimeIntervalNotificationTrigger)?.timeInterval, 5)
    }
    func testAJoinIsToldOncePerRequest() {
        JoinAlerts.notify(cid: "x1", who: "Pat", room: "Den")
        JoinAlerts.notify(cid: "x1", who: "Pat", room: "Den")
        XCTAssertEqual(log.ids, ["ask.x1"])
        XCTAssertEqual(log.posted.first?.content.title, "Pat wants to join Den")
        XCTAssertEqual(log.posted.first?.content.body, TiltWords.joinNoticeBody)
    }
    /// The real way: the notification center (no permission is asked for, so it is not shown).
    func testANoticeGoesToTheNotificationCenter() async {
        log.restore()
        Notices.post(UNNotificationRequest(identifier: "tests.notice", content: UNMutableNotificationContent(), trigger: nil))
        await settle()
        UNUserNotificationCenter.current().removeDeliveredNotifications(withIdentifiers: ["tests.notice"])
        log = NoticeLog()
    }
    func testAJoinNoticeOpensTheJoinPage() {
        func request(_ id: String, _ info: [AnyHashable: Any] = [:]) -> UNNotificationRequest {
            let c = UNMutableNotificationContent(); c.userInfo = info
            return UNNotificationRequest(identifier: id, content: c, trigger: nil)
        }
        XCTAssertTrue(NoticePresenter.opensJoin(request("ask.x1")))
        XCTAssertTrue(NoticePresenter.opensJoin(request("abc", ["ck": ["x": 1]])), "an iCloud notice")
        XCTAssertFalse(NoticePresenter.opensJoin(request("huboff")))
    }

    // ---- "Tilt Hub is offline"
    func testOfflineIsToldOnceAfterThreeMinutesOnTheHomeWiFi() async {
        HubOffline.router = { "home" }
        await HubOffline.answered()
        await HubOffline.missed(since: Date())
        XCTAssertTrue(log.posted.isEmpty, "a moment's restart")
        await HubOffline.missed(since: Date().addingTimeInterval(-200))
        XCTAssertEqual(log.ids, ["huboff"])
        XCTAssertEqual(log.posted.first?.content.title, AlertWords.title(kind: "hub-offline", room: "Tilt Hub", detail: ""))
        await HubOffline.missed(since: Date().addingTimeInterval(-300))
        XCTAssertEqual(log.posted.count, 1, "once per outage")
        await HubOffline.answered()
        await HubOffline.missed(since: Date().addingTimeInterval(-200))
        XCTAssertEqual(log.posted.count, 2, "a new outage")
    }
    func testAwayFromHomeNothingIsTold() async {
        HubOffline.router = { "home" }
        await HubOffline.answered()
        HubOffline.router = { "a café" }
        await HubOffline.missed(since: Date().addingTimeInterval(-200))
        HubOffline.router = { nil }
        await HubOffline.missed(since: Date().addingTimeInterval(-200))
        XCTAssertTrue(log.posted.isEmpty)
    }
    func testTheBackgroundCheckKeepsItsOwnFirstMiss() async {
        HubOffline.router = { "home" }
        await HubOffline.answered()
        await HubOffline.missed(since: nil)
        XCTAssertTrue(log.posted.isEmpty, "the first miss is noted")
        await HubOffline.missed(since: nil)
        XCTAssertTrue(log.posted.isEmpty, "still under three minutes")
        UserDefaults.standard.set(Date().addingTimeInterval(-200).timeIntervalSince1970, forKey: "huboff.first")
        await HubOffline.missed(since: nil)
        XCTAssertEqual(log.ids, ["huboff"])
    }
    func testTheRouterIsReadFromTheNetwork() async {
        _ = await HubOffline.wifiRouter()           // a simulator may or may not be on Wi-Fi: it answers either way
    }

    // ---- the background check
    func testTheBackgroundCheckAsksControllersNotOnAHub() async {
        Keychain.save(Demo.id, Data(repeating: 7, count: 32))
        TiltActions.publish([ControllerRecord(id: Demo.id, name: "Demo", host: Demo.host, cid: "demo", owner: true)])
        await BatteryAlerts.backgroundCheck()           // the demo battery is fine and nobody asks: nothing to tell
        XCTAssertTrue(log.posted.isEmpty)
        TiltActions.publish([])
    }
    func testTheBackgroundCheckToldTheHubIsOffline() async {
        HubOffline.router = { "home" }
        await HubOffline.answered()
        UserDefaults.standard.set(Date().addingTimeInterval(-200).timeIntervalSince1970, forKey: "huboff.first")
        let r = HubRecord(id: "h-none", host: "192.0.2.1", cid: "0102", owner: true)
        Keychain.delete("hub-h-none")
        Keychain.save(HubWatch.recordKey, try! JSONEncoder().encode(r))
        await BatteryAlerts.backgroundCheck()           // no key for it: no client, so not answering
        Keychain.delete(HubWatch.recordKey)
        XCTAssertEqual(log.ids, ["huboff"])
    }
}
