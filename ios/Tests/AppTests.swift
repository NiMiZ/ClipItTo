@testable import ClipItTo
import XCTest

final class AppTests: XCTestCase {
    private let secret = Data(0..<16)
    private let base32 = "AAAQEAYEAUDAOCAJBIFQYDIOB4"

    func testPairingCodeFromALink() throws {
        let code = try XCTUnwrap(PairingCode(link: "clipitto://pair?a=192.168.1.20,10.0.0.5&p=48211&s=\(base32)"))
        XCTAssertEqual(code.addresses, ["192.168.1.20", "10.0.0.5"])
        XCTAssertEqual(code.port, 48211)
        XCTAssertEqual(code.secret, secret)
        XCTAssertEqual(PairingCode(link: "clipitto://pair?a=192.168.1.20%2C10.0.0.5&p=48211&s=\(base32)"), code)
    }

    func testPairingCodeTyped() throws {
        let spaced = "aaaq eaye auda-ocaj bifq ydio b4"
        XCTAssertEqual(PairingCode(address: " 192.168.1.20:48211 ", code: spaced)?.secret, secret)
        XCTAssertNotNil(PairingCode(address: "", code: "clipitto://pair?a=192.168.1.20&p=48211&s=\(base32)"))
        XCTAssertNil(PairingCode(address: "192.168.1.20", code: base32), "no port")
        XCTAssertNil(PairingCode(address: "192.168.1.20:0", code: base32))
        XCTAssertNil(PairingCode(address: "192.168.1.20:48211", code: "AAAQ"), "too short")
        XCTAssertNil(PairingCode(address: "192.168.1.20:48211", code: base32 + "AA"), "too long")
        XCTAssertNil(PairingCode(address: "192.168.1.20:48211", code: "1" + base32.dropFirst()))
        XCTAssertNil(PairingCode(link: "https://example.com/?a=192.168.1.20&p=48211&s=\(base32)"))
    }

    func testOnlyHomeAddresses() {
        for home in ["10.0.0.1", "172.16.0.1", "172.31.255.254", "192.168.1.20", "169.254.3.4"] {
            XCTAssertEqual(HomeAddress(home)?.text, home)
        }
        for other in ["8.8.8.8", "172.32.0.1", "192.169.1.1", "127.0.0.1", "example.com", "192.168.1", "192.168.1.20.5", "192.168.1.", "192.168.1.300", ""] {
            XCTAssertNil(HomeAddress(other), other)
        }
    }

    func testSearchFindsEveryWord() {
        let row = Row(Copy(id: 1, time: 0, note: "Example Bank", group: "Work/Servers", text: "ssh ADMIN@db-01"))
        XCTAssertTrue(row.matches(["admin", "bank"]))
        XCTAssertTrue(row.matches([]))
        XCTAssertFalse(row.matches(["admin", "mail"]))
        XCTAssertEqual(row.group, "Work › Servers")
        XCTAssertEqual(Row(Copy(id: 2, time: 0, sealed: Data([1]))).title, "Password")
    }

    func testTheSharedKeyIsKeptAndForgotten() throws {
        let store = try Store()
        try store.setSharedKey(secret)
        XCTAssertEqual(try store.sharedKey(), secret)
        try store.save(Snapshot(passwords: [], copies: [Copy(id: 1, time: 0, text: "a")], left: 0))
        XCTAssertEqual(store.copies()?.copies.count, 1)
        try store.forget(Settings(onlyByButton: true))
        XCTAssertNil(try store.sharedKey())
        XCTAssertNil(store.copies())
        XCTAssertTrue(try store.settings().onlyByButton)
    }

    func testSettingsOfVersion010Open() throws {
        let file = #"{"onlyByButton":true,"pairing":{"pc":"desk","addresses":["192.168.1.20"],"port":48211,"lastSync":788000000}}"#
        let settings = try JSONDecoder().decode(Settings.self, from: Data(file.utf8))
        XCTAssertTrue(settings.onlyByButton)
        XCTAssertEqual(settings.pairing?.pc, "desk")
        XCTAssertNoThrow(try JSONDecoder().decode(Settings.self, from: Data(#"{"onlyByButton":false}"#.utf8)))
    }

    func testOnlyTheOwnNetworkIsAsked() throws {
        let home = Link.neighbours(of: try XCTUnwrap(HomeAddress("192.168.1.20")), mask: [255, 255, 255, 0])
        XCTAssertEqual(home.count, 254)
        XCTAssertEqual(home.last?.text, "192.168.1.254")
        XCTAssertEqual(Link.neighbours(of: try XCTUnwrap(HomeAddress("10.1.2.3")), mask: [255, 0, 0, 0]).count, 254)
        let hotspot = Link.neighbours(of: try XCTUnwrap(HomeAddress("172.20.10.2")), mask: [255, 255, 255, 240])
        XCTAssertEqual(hotspot.map(\.text), (1...15).map { "172.20.10.\($0)" })
    }

    private struct Paired: Decodable { let key: Data }
    private struct Synced: Decodable {
        let fingerprint: String
        let data: Snapshot?
    }

    /// Against the PC's own code: `tst_phonesync serveThePhoneApp` (.github/workflows/ios.yml).
    func testWithThePC() async throws {
        guard let file = ProcessInfo.processInfo.environment["CLIPITTO_LINK"] else { throw XCTSkip("no PC: CLIPITTO_LINK is not set") }
        let code = try XCTUnwrap(PairingCode(link: String(contentsOfFile: file, encoding: .utf8)))
        func ask(_ request: String, _ key: Data, at addresses: [String]) async throws -> Data {
            try await Link.ask(addresses, port: code.port, shared: key, request: Data(request.utf8)).0
        }
        let once = PhoneLink.pairingKey(code.secret)
        let key = try JSONDecoder().decode(Paired.self, from: await ask(#"{"op":"pair","name":"iPhone"}"#, once, at: code.addresses)).key

        let first = try JSONDecoder().decode(Synced.self, from: await ask(#"{"op":"sync","have":""}"#, key, at: code.addresses))
        let snapshot = try XCTUnwrap(first.data)
        XCTAssertEqual(snapshot.copies.count, 31)
        XCTAssertEqual(snapshot.passwords.count, 2)
        let again = try await ask(#"{"op":"sync","have":"\#(first.fingerprint)"}"#, key, at: code.addresses)
        XCTAssertNil(try JSONDecoder().decode(Synced.self, from: again).data, "nothing changed")

        let vault = try XCTUnwrap(snapshot.vault)
        func unwrap(_ password: String) -> Data? {
            PhoneLink.unwrapVault(password: Data(password.utf8), salt: vault.salt, blocks: vault.blocks, passes: vault.passes, wrapped: vault.wrapped)
        }
        XCTAssertNil(unwrap("wrong"))
        let opener = try XCTUnwrap(unwrap("master"))
        let bank = try XCTUnwrap(snapshot.passwords.first { $0.note == "Example Bank" }?.sealed)
        XCTAssertEqual(PhoneLink.openSealed(bank, secret: opener), Data("hunter2 é".utf8))

        let known = try XCTUnwrap(code.addresses.first)
        let found = await Link.find(port: code.port, shared: key)
        XCTAssertEqual(found?.text, known, "asking the whole network")
        do {
            _ = try await ask(#"{"op":"sync"}"#, once, at: code.addresses)
            XCTFail("the code worked twice")
        } catch LinkError.refused {}
    }
}
