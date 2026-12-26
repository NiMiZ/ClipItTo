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
        sleep(1) // the sheet's animation
        picture("5 a copy")
        app.buttons["closeSheet"].tap()
        app.buttons["Close"].firstMatch.tap() // ends the search
        openAPassword(face: try XCTUnwrap(ProcessInfo.processInfo.environment["CLIPITTO_FACE"]))
    }

    /// Face ID asks, nothing opens without a face, and a matching one opens the password. The workflow shows the simulator a
    /// face every two seconds while the file `face` is there.
    private func passFaceID(face: String, _ password: XCUIElement) {
        let faceID = XCUIApplication(bundleIdentifier: "com.apple.springboard").staticTexts["Face ID"]
        XCTAssertTrue(faceID.waitForExistence(timeout: 30), "the app must ask for Face ID")
        XCTAssertFalse(password.waitForExistence(timeout: 5), "a password without a face")
        XCTAssertTrue(FileManager.default.createFile(atPath: face, contents: nil))
        XCTAssertTrue(password.waitForExistence(timeout: 30))
        XCTAssertNoThrow(try FileManager.default.removeItem(atPath: face))
    }

    private func openAPassword(face: String) {
        let bank = app.staticTexts["Example Bank"]
        XCTAssertTrue(bank.waitForExistence(timeout: 10))
        bank.tap()
        let master = app.secureTextFields.firstMatch
        let isAsked = master.waitForExistence(timeout: 10)
        picture("6 master password")
        XCTAssertTrue(isAsked)
        master.tap()
        master.typeText("wrong")
        app.buttons["Unlock"].tap()
        XCTAssertTrue(app.staticTexts["Wrong master password"].waitForExistence(timeout: 60))
        picture("7 wrong master password")
        master.tap()
        master.typeText("master")
        app.buttons["Unlock"].tap()
        let password = app.staticTexts["password"]
        passFaceID(face: face, password)
        picture("8 password")
        XCTAssertEqual(password.label, "hunter2 é")
        app.buttons["Copy"].tap()
        XCTAssertTrue(app.staticTexts["Copied; leaves the clipboard in a minute"].waitForExistence(timeout: 5))
        // The second time without the master password, but with Face ID again.
        sleep(5) // a face that was already on its way
        bank.tap()
        passFaceID(face: face, password)
        XCUIDevice.shared.press(.home)
        app.activate()
        XCTAssertTrue(bank.waitForExistence(timeout: 10))
        XCTAssertFalse(password.exists, "a password must not stay open in the background")
    }
}
