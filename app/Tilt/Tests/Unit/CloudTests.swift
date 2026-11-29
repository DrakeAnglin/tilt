// The notices between phones through iCloud (Tilt/Cloud.swift), against an in-memory database.
import CloudKit
import CryptoKit
import XCTest
@testable import Tilt

@MainActor
final class CloudTests: XCTestCase {
    private var cloud: FakeCloud!
    private let topic = "t-\(UUID().uuidString)"
    override func setUp() {
        cloud = FakeCloud(); Cloud.db = cloud; Cloud.lastTry = [:]
        let c = cloud!
        Cloud.account = { try await c.accountStatus() }
    }
    override func tearDown() {
        Cloud.db = nil; Cloud.account = nil; Cloud.lastTry = [:]
        for k in ["cloud.watch.", "cloud.alerts."] { UserDefaults.standard.removeObject(forKey: k + topic) }
    }

    func testSignedInIsWhatICloudSays() async {
        var on = await Cloud.signedIn()
        XCTAssertTrue(on)
        cloud.status = .noAccount
        on = await Cloud.signedIn()
        XCTAssertFalse(on)
        cloud.failing = true
        on = await Cloud.signedIn()
        XCTAssertFalse(on)
    }

    func testAJoinIsPostedAndCleared() async throws {
        await Cloud.postJoin(topic: topic, cid: "c1", who: "Pat", room: "Den")
        let r = try XCTUnwrap(cloud.records["join-c1"])
        XCTAssertEqual(r.recordType, "Join")
        XCTAssertEqual(r["topic"] as? String, topic)
        XCTAssertEqual(r["who"] as? String, "Pat")
        XCTAssertEqual(r["room"] as? String, "Den")
        await Cloud.clearJoin(cid: "c1")
        XCTAssertNil(cloud.records["join-c1"])
    }
    func testNoJoinWithoutATopicAndAFailedSaveIsOnlyLogged() async {
        await Cloud.postJoin(topic: "", cid: "c1", who: "Pat", room: "Den")
        XCTAssertTrue(cloud.records.isEmpty)
        cloud.failing = true
        await Cloud.postJoin(topic: topic, cid: "c1", who: "Pat", room: "Den")
        await Cloud.postGone(cid: "c1", proof: "p")
        XCTAssertTrue(cloud.records.isEmpty)
    }

    func testWatchSubscribesToJoinsAndAlertsOnce() async throws {
        await Cloud.watch(topic: topic)
        let join = try XCTUnwrap(cloud.subscriptions["join-\(topic)"] as? CKQuerySubscription)
        XCTAssertEqual(join.recordType, "Join")
        XCTAssertEqual(join.notificationInfo?.titleLocalizationKey, "JOIN_TITLE")
        let alert = try XCTUnwrap(cloud.subscriptions["alert-\(topic)"] as? CKQuerySubscription)
        XCTAssertEqual(alert.recordType, "Alert")
        XCTAssertEqual(alert.notificationInfo?.shouldSendMutableContent, true)
        XCTAssertEqual(alert.notificationInfo?.desiredKeys, ["kind", "name", "detail", "port"])
        XCTAssertTrue(UserDefaults.standard.bool(forKey: "cloud.watch.\(topic)"))
        XCTAssertTrue(UserDefaults.standard.bool(forKey: "cloud.alerts.\(topic)"))
        cloud.subscriptions = [:]
        await Cloud.watch(topic: topic)
        XCTAssertTrue(cloud.subscriptions.isEmpty, "done once per topic")
    }
    func testAnEmptyTopicIsNotWatched() async {
        await Cloud.watch(topic: "")
        XCTAssertTrue(cloud.subscriptions.isEmpty)
    }
    /// The first time, iCloud does not know a "Join" yet: one is saved and taken away, then the subscription works.
    func testTheFirstWatchTeachesICloudWhatAJoinIs() async {
        cloud.subscriptionFailures = 2                  // the alerts one, then the first join one
        await Cloud.watch(topic: topic)
        XCTAssertNotNil(cloud.subscriptions["join-\(topic)"])
        XCTAssertTrue(cloud.records.isEmpty, "the setup record was taken away again")
    }
    func testAFailedWatchWaitsFiveMinutesBeforeTryingAgain() async {
        cloud.subscriptionFailures = 3                  // alerts, join, join again
        await Cloud.watch(topic: topic)
        XCTAssertTrue(cloud.subscriptions.isEmpty)
        XCTAssertFalse(UserDefaults.standard.bool(forKey: "cloud.watch.\(topic)"))
        await Cloud.watch(topic: topic)
        XCTAssertTrue(cloud.subscriptions.isEmpty, "a moment later: not tried again")
        Cloud.lastTry = [:]
        await Cloud.watch(topic: topic)
        XCTAssertNotNil(cloud.subscriptions["join-\(topic)"])
        XCTAssertNotNil(cloud.subscriptions["alert-\(topic)"])
    }

    func testUnwatchTakesBothSubscriptionsAway() async {
        await Cloud.watch(topic: topic)
        await Cloud.unwatch(topic: topic)
        XCTAssertEqual(Set(cloud.deletedSubscriptions), ["join-\(topic)", "alert-\(topic)"])
        XCTAssertFalse(UserDefaults.standard.bool(forKey: "cloud.watch.\(topic)"))
        XCTAssertFalse(UserDefaults.standard.bool(forKey: "cloud.alerts.\(topic)"))
        cloud.deletedSubscriptions = []
        await Cloud.unwatch(topic: topic)
        XCTAssertTrue(cloud.deletedSubscriptions.isEmpty, "nothing watched, nothing to take away")
    }

    func testTheRemovalProofMatchesTheFirmware() {
        XCTAssertEqual(Cloud.proof(key: SymmetricKey(data: Data(0..<32))), "4dfa3acdc02eec5dcd9abb405f387e13")
    }
    func testGoneOnlyWithTheControllersProof() async {
        let key = SymmetricKey(data: Data(0..<32))
        var gone = await Cloud.gone(cid: "c1", key: key)
        XCTAssertFalse(gone, "no note")
        await Cloud.postGone(cid: "c1", proof: "")
        XCTAssertTrue(cloud.records.isEmpty, "no proof, no note")
        await Cloud.postGone(cid: "c1", proof: "not it")
        gone = await Cloud.gone(cid: "c1", key: key)
        XCTAssertFalse(gone, "someone else's proof")
        await Cloud.postGone(cid: "c1", proof: Cloud.proof(key: key))
        gone = await Cloud.gone(cid: "c1", key: key)
        XCTAssertTrue(gone)
    }
}
