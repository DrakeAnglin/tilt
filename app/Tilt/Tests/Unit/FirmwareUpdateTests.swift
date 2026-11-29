// Firmware updates (Tilt/FirmwareUpdate.swift): the release list, the download check, what is offered to whom.
import CryptoKit
import SwiftUI
import XCTest
@testable import Tilt

/// The network as the release list sees it: one answer per file name, counted.
final class FakeWeb: @unchecked Sendable {
    private let lock = NSLock()
    private var files: [String: (Int, Data)] = [:]
    private var asked: [String] = []
    func put(_ name: String, _ body: String, status: Int = 200) { lock.withLock { files[name] = (status, Data(body.utf8)) } }
    func put(_ name: String, data: Data) { lock.withLock { files[name] = (200, data) } }
    var count: Int { lock.withLock { asked.count } }
    func fetch(_ url: URL) async throws -> (Data, URLResponse) {
        let (st, d): (Int, Data) = try lock.withLock {
            asked.append(url.lastPathComponent)
            guard let f = files[url.lastPathComponent] else { throw URLError(.cannotFindHost) }
            return f
        }
        return (d, HTTPURLResponse(url: url, statusCode: st, httpVersion: nil, headerFields: nil)!)
    }
}

@MainActor
final class FirmwareUpdatesTests: XCTestCase {
    private var defaults: UserDefaults!
    override func setUp() { defaults = UserDefaults(suiteName: "fw-tests-\(UUID().uuidString)") }

    private let listing = #"{"stable":{"version":"2.3.0","file":"c.bin","size":3,"sha256":"x","notes":"Faster."},"beta":{"version":"2.4.0-beta1","file":"b.bin","size":3,"sha256":"y"},"hub":{"version":"0.4.0","file":"h.bin","size":3,"sha256":"z"}}"#
    private func updates(_ web: FakeWeb, developer: Bool = false) -> FirmwareUpdates {
        FirmwareUpdates(fetch: { try await web.fetch($0) }, defaults: defaults, developer: developer)
    }

    func testTheListIsReadAtMostOnceAnHour() async {
        let web = FakeWeb(); web.put("firmware.json", listing)
        let u = updates(web)
        await u.check()
        XCTAssertEqual(u.stable?.version, "2.3.0")
        XCTAssertEqual(u.beta?.version, "2.4.0-beta1")
        XCTAssertEqual(u.hub?.version, "0.4.0")
        await u.check()
        XCTAssertEqual(web.count, 1)
        await u.check(force: true)
        XCTAssertEqual(web.count, 2)
    }
    func testABadListChangesNothing() async {
        let web = FakeWeb(); web.put("firmware.json", "not json")
        let u = updates(web)
        await u.check()
        XCTAssertNil(u.latest)
        web.put("firmware.json", listing, status: 404)
        await u.check(force: true)
        XCTAssertNil(u.latest)
    }
    func testNewerAndTheHub() async {
        let web = FakeWeb(); web.put("firmware.json", listing)
        let u = updates(web)
        await u.check()
        XCTAssertEqual(u.newer(than: "2.2.0")?.version, "2.3.0")
        XCTAssertNil(u.newer(than: "2.3.0"))
        XCTAssertNil(u.newer(than: "2.4.0"))
        XCTAssertEqual(u.hubUpdate(from: "0.3.5")?.version, "0.4.0")
        XCTAssertNil(u.hubUpdate(from: "0.4.0"))
    }
    func testBetaAndTheListAddressOnlyInADeveloperBuild() async {
        defaults.set(true, forKey: Prefs.firmwareBeta)
        defaults.set("https://example.com/mine/list.json", forKey: Prefs.firmwareSource)
        let web = FakeWeb(); web.put("firmware.json", listing); web.put("list.json", listing)
        let plain = updates(web)
        XCTAssertEqual(plain.source?.absoluteString, FirmwareUpdates.defaultSource)
        await plain.check()
        XCTAssertEqual(plain.latest?.version, "2.3.0")
        let dev = updates(web, developer: true)
        XCTAssertEqual(dev.source?.absoluteString, "https://example.com/mine/list.json")
        await dev.check()
        XCTAssertEqual(dev.latest?.version, "2.4.0-beta1")
        defaults.set("", forKey: Prefs.firmwareSource)
        XCTAssertEqual(dev.source?.absoluteString, FirmwareUpdates.defaultSource, "an empty address is the default")
    }
    func testADownloadIsCheckedAgainstTheList() async throws {
        let file = Data("abc".utf8), sha = Data(SHA256.hash(data: file)).hex
        let web = FakeWeb(); web.put("c.bin", data: file)
        let u = updates(web)
        let d = try await u.download(Fixture.release("2.3.0", file: "c.bin", sha: sha))
        XCTAssertEqual(d, file)
        do { _ = try await u.download(file: "c.bin", sha: "00"); XCTFail("damaged") }
        catch { XCTAssertEqual(error.localizedDescription, "The downloaded update was damaged. Try again.") }
        web.put("c.bin", "", status: 500)
        do { _ = try await u.download(file: "c.bin", sha: sha); XCTFail("not there") }
        catch { XCTAssertEqual(error.localizedDescription, "The update could not be downloaded.") }
    }
    func testTheInstallerNeedsTheHub() {
        XCTAssertThrowsError(try FirmwareUpdates.installer(), "this iPhone is on no Tilt Hub")
    }

    func testAGuestIsOfferedNoUpdate() async {
        let web = FakeWeb(); web.put("firmware.json", listing)
        let u = updates(web)
        await u.check()
        let guest = await Fixture.controller(owner: false)          // the demo room runs 2.2.0
        let g = FirmwareOffer(controller: guest, updates: u, devMode: true, developer: true)
        XCTAssertNil(g.next, "no Update button for a Guest")
        XCTAssertFalse(g.fromFile, "no Install from File for a Guest")
        XCTAssertFalse(g.latest)
        let owner = await Fixture.controller(owner: true)
        let o = FirmwareOffer(controller: owner, updates: u, devMode: true, developer: true)
        XCTAssertEqual(o.next?.version, "2.3.0")
        XCTAssertTrue(o.fromFile)
        XCTAssertFalse(FirmwareOffer(controller: owner, updates: u, devMode: false, developer: true).fromFile)
        XCTAssertFalse(FirmwareOffer(controller: owner, updates: u, devMode: true, developer: false).fromFile)
        let none = FirmwareOffer(controller: owner, updates: updates(FakeWeb()), devMode: false)
        XCTAssertFalse(none.latest, "no list yet: not called the latest")
    }
    func testTheLatestIsSaid() async {
        let web = FakeWeb(); web.put("firmware.json", #"{"stable":{"version":"2.2.0","file":"c.bin","size":3,"sha256":"x"}}"#)
        let u = updates(web)
        await u.check()
        let c = await Fixture.controller(owner: false)
        XCTAssertTrue(FirmwareOffer(controller: c, updates: u, devMode: false).latest)
    }
    func testJobsAndSteps() {
        let r = Fixture.release("2.3.0")
        XCTAssertEqual(FirmwareJob.release(r).id, "2.3.0")
        XCTAssertEqual(FirmwareJob.release(r).title, "Firmware 2.3.0")
        XCTAssertEqual(FirmwareJob.file(Data(), "my.bin").id, "my.bin")
        XCTAssertEqual(FirmwareJob.file(Data(), "my.bin").title, "my.bin")
        XCTAssertEqual([FirmwareStep.downloading, .sending, .hub(40), .restarting, .confirming, .done("2.3.0")].map(\.order), [0, 1, 1, 2, 3, 4])
    }
    func testTheScreensLayOut() async {
        let c = await Fixture.controller()
        await Fixture.render(NavigationStack { List { FirmwareSection(controller: c) } })
        for job in [FirmwareJob.release(Fixture.release("2.3.0")), .file(Data([1, 2]), "my.bin")] {
            await Fixture.render(FirmwareInstallSheet(job: job, controller: c), settle: 0.6)    // no hub: it says so
        }
    }
}
