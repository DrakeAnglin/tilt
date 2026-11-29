// Turning Bonjour's announcements into found controllers and the found Tilt Hub (Tilt/Discovery.swift, Tilt/Hub.swift).
import Network
import XCTest
@testable import Tilt

final class DiscoveryTests: XCTestCase {
    private func txt(_ d: [String: String]) -> NWTXTRecord { NWTXTRecord(d) }

    func testEachAnnouncedControllerIsFoundByName() {
        let found = Discovery.found([
            txt(["id": "b", "name": "Office", "ip": "10.0.0.2/c/b", "owned": "1", "via": "hub"]),
            txt(["id": "a", "ip": "10.0.0.2/c/a", "owned": "0", "via": "hub"]),
        ])
        XCTAssertEqual(found, [FoundController(id: "a", name: "Blinds", host: "10.0.0.2/c/a", owned: false),
                               FoundController(id: "b", name: "Office", host: "10.0.0.2/c/b", owned: true)])
    }
    func testAnAnnouncementWithNoAddressIsLeftOut() {
        XCTAssertTrue(Discovery.found([txt(["id": "a", "ip": ""]), txt(["id": "b", "ip": "0.0.0.0"]), txt(["ip": "10.0.0.9"]),
                                       txt(["id": "c"])]).isEmpty)
    }
    /// An old Wi-Fi announcement can linger in the phone's cache: the hub's one wins, whichever comes first.
    func testTheHubsAnnouncementWinsOverAnOldOne() {
        let old = txt(["id": "a", "name": "Den", "ip": "10.0.0.50"]), hub = txt(["id": "a", "name": "Den", "ip": "10.0.0.2/c/a", "via": "hub"])
        XCTAssertEqual(Discovery.found([old, hub]).map(\.host), ["10.0.0.2/c/a"])
        XCTAssertEqual(Discovery.found([hub, old]).map(\.host), ["10.0.0.2/c/a"])
        XCTAssertEqual(Discovery.found([old, old]).map(\.host), ["10.0.0.50"], "one each")
    }

    func testTheHubIsTheLastAnnouncementWithAnAddress() {
        XCTAssertNil(HubWatch.foundHub([]))
        XCTAssertNil(HubWatch.foundHub([txt(["id": "h", "ip": "0.0.0.0"]), txt(["id": "h", "ip": ""]), txt(["id": "h"])]))
        XCTAssertEqual(HubWatch.foundHub([txt(["id": "h1", "ip": "10.0.0.2", "owned": "1"]), txt(["ip": "10.0.0.3"])]),
                       .init(host: "10.0.0.3", id: "", owned: false))
        XCTAssertEqual(HubWatch.foundHub([txt(["id": "h1", "ip": "10.0.0.2", "owned": "1"])]), .init(host: "10.0.0.2", id: "h1", owned: true))
    }
}
