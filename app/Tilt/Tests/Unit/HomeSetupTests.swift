// Add to Apple Home in one tap (Tilt/HomeSetup.swift): the code to show, and what Apple's add screen answered. Apple's
// screen itself is a fake here: it needs a real iPhone and a person.
import HomeKit
import XCTest
@testable import Tilt

@MainActor
final class HomeSetupTests: XCTestCase {
    private let good = HomeSetup.Code(code: "34970112332", qr: "MT:-24J0AFN00KA0648G00")      // the Matter spec's example device
    private var real: ((HMAccessorySetupRequest) async throws -> Void)!
    override func setUp() { real = HomeSetup.setUp }
    override func tearDown() { HomeSetup.setUp = real }

    func testShowCodeGivesTheCodeWithoutApplesScreen() async throws {
        var opened = 0
        HomeSetup.setUp = { _ in opened += 1 }
        let shown = try await HomeSetup.start(name: "Den", showCode: true) { self.good }
        XCTAssertEqual(shown?.qr, good.qr)
        XCTAssertNil(shown?.note)
        XCTAssertEqual(opened, 0)
    }
    func testABrokenCodeIsShownSayingWhy() async throws {
        let shown = try await HomeSetup.start(name: "Den", showCode: false) { HomeSetup.Code(code: "", qr: "MT:not-a-code") }
        XCTAssertEqual(shown?.note, HomeSetup.badCode)
    }
    func testAddedOrClosedShowsNothing() async throws {
        var names: [String?] = []
        HomeSetup.setUp = { names.append($0.suggestedAccessoryName) }
        let added = try await HomeSetup.start(name: "Den", showCode: false) { self.good }
        XCTAssertNil(added)
        XCTAssertEqual(names, ["Den"], "Apple's screen opened once, the name suggested")
        HomeSetup.setUp = { _ in throw HMError(.operationCancelled) }
        let closed = await HomeSetup.add(qr: good.qr, code: good.code, name: nil)
        XCTAssertNil(closed, "closed by the person: nothing more to show")
    }
    func testAppleHomeRefusingShowsTheCode() async throws {
        HomeSetup.setUp = { _ in throw HMError(.insufficientPrivileges) }
        let shown = try await HomeSetup.start(name: "Den", showCode: false) { self.good }
        XCTAssertEqual(shown?.note, HomeSetup.notOpened)
        XCTAssertEqual(shown?.code, good.code)
    }
    func testAPageClosedMeanwhileOpensNothing() async {
        var opened = 0
        HomeSetup.setUp = { _ in opened += 1 }
        let task = Task { try await HomeSetup.start(name: "Den", showCode: false) { withUnsafeCurrentTask { $0?.cancel() }; return self.good } }
        let result = await task.result
        XCTAssertThrowsError(try result.get())
        XCTAssertEqual(opened, 0)
    }
}
