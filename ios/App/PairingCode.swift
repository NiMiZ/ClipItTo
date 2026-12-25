import Foundation

/// What the QR code says: where the PC is, and the secret that works once.
struct PairingCode: Equatable {
    let addresses: [String]
    let port: UInt16
    let secret: Data

    private static let alphabet = Array("ABCDEFGHIJKLMNOPQRSTUVWXYZ234567")
    private static let secretBytes = 16

    /// `clipitto://pair?a=192.168.1.20,10.0.0.5&p=48211&s=...`
    init?(link: String) {
        guard link.hasPrefix("clipitto://pair?"), let items = URLComponents(string: link)?.queryItems else { return nil }
        func value(_ name: String) -> String { items.first { $0.name == name }?.value ?? "" }
        self.init(addresses: value("a").components(separatedBy: ","), port: value("p"), code: value("s"))
    }

    /// Typed: `192.168.1.20:48211`, and the code with or without spaces. A pasted link in either field works too.
    init?(address: String, code: String) {
        let address = address.trimmingCharacters(in: .whitespacesAndNewlines)
        let code = code.trimmingCharacters(in: .whitespacesAndNewlines)
        if let pasted = PairingCode(link: address) ?? PairingCode(link: code) {
            self = pasted
            return
        }
        let parts = address.components(separatedBy: ":")
        guard parts.count == 2 else { return nil }
        self.init(addresses: [parts[0]], port: parts[1], code: code)
    }

    private init?(addresses: [String], port: String, code: String) {
        let usable = addresses.filter { HomeAddress($0) != nil }
        guard !usable.isEmpty, let port = UInt16(port), port > 0, let secret = Self.fromBase32(code) else { return nil }
        self.addresses = usable
        self.port = port
        self.secret = secret
    }

    private static func fromBase32(_ text: String) -> Data? {
        var out = Data()
        var bits = 0
        var count = 0
        for c in text.uppercased() where c != " " && c != "-" {
            guard let value = alphabet.firstIndex(of: c) else { return nil }
            bits = (bits << 5) | value
            count += 5
            if count >= 8 {
                count -= 8
                out.append(UInt8(bits >> count))
                bits &= (1 << count) - 1
            }
        }
        return out.count == secretBytes ? out : nil
    }
}
