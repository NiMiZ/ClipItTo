import Foundation

struct Pairing: Codable {
    var pc: String
    var addresses: [String]
    let port: UInt16
    var lastSync: Date?
}

/// The file of every earlier version must open: a field that is added has to be optional (AppTests has a file of 0.1.0).
struct Settings: Codable {
    /// Off: the PC is asked each time the app is opened. On: only with Sync now.
    var onlyByButton = false
    var pairing: Pairing?
}

/// What the iPhone keeps: files that iOS encrypts and opens only while the iPhone is unlocked, left out of iCloud and backups.
/// The key shared with the PC is in the Keychain.
struct Store {
    private static let account = "pc"
    private let settingsFile: URL
    private let copiesFile: URL

    init() throws {
        var folder = URL.applicationSupportDirectory.appending(path: "private", directoryHint: .isDirectory)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        var values = URLResourceValues()
        values.isExcludedFromBackup = true
        try folder.setResourceValues(values)
        settingsFile = folder.appending(path: "settings.json")
        copiesFile = folder.appending(path: "copies.json")
        // The Keychain outlives a deleted app: what an earlier installation left there goes.
        if !FileManager.default.fileExists(atPath: settingsFile.path) {
            removeKeys()
        }
    }

    func settings() throws -> Settings {
        guard FileManager.default.fileExists(atPath: settingsFile.path) else { return Settings() }
        let data = try Data(contentsOf: settingsFile)
        return (try? JSONDecoder().decode(Settings.self, from: data)) ?? Settings()
    }

    func save(_ settings: Settings) throws { try write(settings, to: settingsFile) }

    /// nil: nothing yet, or not readable (then the next sync fetches everything).
    func copies() -> Snapshot? {
        (try? Data(contentsOf: copiesFile)).flatMap { try? JSONDecoder().decode(Snapshot.self, from: $0) }
    }

    func save(_ copies: Snapshot) throws { try write(copies, to: copiesFile) }

    func sharedKey() throws -> Data? { try Keychain.key(service: Keychain.link, account: Self.account) }

    /// Another PC, or the same one again: nothing of the pairing before it stays.
    func setSharedKey(_ key: Data) throws {
        try removeCopies()
        removeKeys()
        try Keychain.set(key, service: Keychain.link, account: Self.account)
    }

    /// Everything that came from the PC, and the way to it.
    func forget(_ settings: Settings) throws {
        removeKeys()
        try removeCopies() // first: a full disk can keep the settings from being written
        try save(settings)
    }

    private func removeKeys() {
        Keychain.remove(Keychain.link)
        Keychain.remove(Keychain.vault)
    }

    func removeCopies() throws {
        if FileManager.default.fileExists(atPath: copiesFile.path) {
            try FileManager.default.removeItem(at: copiesFile)
        }
    }

    private func write(_ value: some Encodable, to file: URL) throws {
        try JSONEncoder().encode(value).write(to: file, options: [.atomic, .completeFileProtection])
    }
}
