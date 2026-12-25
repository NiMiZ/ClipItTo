import XCTest

/// The app as the user sees it, against the PC's own code. Each screen is kept as a picture in the test's result.
final class ScreenTests: XCTestCase {
    private let app = XCUIApplication()

    private func picture(_ name: String) {
        let shot = XCTAttachment(screenshot: app.screenshot())
        shot.name = name
        shot.lifetime = .keepAlways
        add(shot)
    }

    func testPairSearchAndOpenAPassword() throws {
        guard let file = ProcessInfo.processInfo.environment["CLIPITTO_LINK_SCREENS"] else {
            throw XCTSkip("no PC: CLIPITTO_LINK_SCREENS is not set")
        }
        let link = try String(contentsOfFile: file, encoding: .utf8)
        app.launch()
        picture("1 not paired")
        let start = app.buttons["Pair with a PC"]
        XCTAssertTrue(start.waitForExistence(timeout: 20))
        start.tap()
        let code = app.textFields["Code"]
        XCTAssertTrue(code.waitForExistence(timeout: 10))
        code.tap()
        code.typeText(link)
        picture("2 pairing")
        app.buttons["Pair"].tap()

        XCTAssertTrue(app.staticTexts["Example Bank"].waitForExistence(timeout: 30))
        picture("3 copies")
        let search = app.searchFields.firstMatch
        search.tap()
        search.typeText("admin serv")
        XCTAssertTrue(app.staticTexts["ssh admin@db-01"].waitForExistence(timeout: 10))
        XCTAssertTrue(app.staticTexts["Example Bank"].waitForNonExistence(timeout: 10))
        picture("4 search")
        app.staticTexts["ssh admin@db-01"].tap()
        XCTAssertTrue(app.buttons["Copy"].waitForExistence(timeout: 10))
        picture("5 a copy")
        app.buttons["Close"].tap()
        search.buttons.firstMatch.tap() // clears it
        app.staticTexts["Example Bank"].tap()
        sleep(2)
        picture("6 a password")
    }
}
