import Foundation

/// One copy from the PC. A password has `sealed` instead of `text`.
struct Copy: Codable, Identifiable {
    let id: Int64
    let time: Int64 // ms since 1970
    var note: String?
    var group: String?
    var text: String?
    var sealed: Data?

    var isPassword: Bool { sealed != nil }
}

/// The PC's password vault as it is stored there: the key that opens the passwords, wrapped with the master password.
struct Vault: Codable {
    let salt: Data
    let blocks: UInt32
    let passes: UInt32
    let `public`: Data
    let wrapped: Data
    let open: Bool // the PC has no master password
}

/// Everything the PC sent, as it is stored too.
struct Snapshot: Codable {
    var fingerprint: String? // the PC's name for this state; stored with it, so that the two always belong together
    var vault: Vault?
    let passwords: [Copy]
    let copies: [Copy]
    let left: Int
}

/// A copy as the list shows it, made once: a list of thousands scrolls and searches without work on each row.
struct Row: Identifiable {
    let copy: Copy
    let title: String
    let group: String
    let date: Date
    private let searched: String

    var id: Int64 { copy.id }

    init(_ copy: Copy) {
        self.copy = copy
        let note = copy.note ?? ""
        let text = copy.text ?? ""
        title = !note.isEmpty ? note : copy.isPassword ? "Password"
            : String(text.trimmingCharacters(in: .whitespacesAndNewlines).prefix(300))
        group = (copy.group ?? "").replacingOccurrences(of: "/", with: " › ")
        date = Date(timeIntervalSince1970: Double(copy.time) / 1000)
        searched = [note, copy.group ?? "", text].joined(separator: "\n").lowercased()
    }

    /// `words` in lower case.
    func matches(_ words: [String]) -> Bool { words.allSatisfy { searched.contains($0) } }

    static func all(of snapshot: Snapshot) -> [Row] {
        (snapshot.passwords + snapshot.copies).sorted { $0.time > $1.time }.map(Row.init)
    }
}
