import Observation
import UIKit
import UniformTypeIdentifiers

/// What the PC answers.
private struct Reply: Decodable {
    var error: String?
    var key: Data?
    var pc: String?
    var addresses: [String]?
    var fingerprint: String?
    var data: Snapshot?
}

private struct Request: Encodable {
    let op: String
    var name: String?
    var have: String?
}

/// Told to the user as it is.
struct Problem: Error {
    let text: String

    static let noPasscode = Problem(text: "This iPhone has no passcode. Set one in the Settings app first: it is what protects the passwords here.")
    static let wrongPassword = Problem(text: "Wrong master password")
    static let damaged = Problem(text: "This password could not be opened. Sync again.")
    static let keyLost = Problem(text: "This iPhone lost the key it had for the PC. Pair it again.")
    static let failed = Problem(text: "The PC could not answer. Try again.")
    static let storage = Problem(text: "The copies could not be saved on this iPhone. Is there free space?")

    init(text: String) { self.text = text }

    init(_ error: Error) {
        switch error {
        case let problem as Problem: self = problem
        case LinkError.notFound:
            self.init(text: "The PC was not found. Is it on, with ClipItTo running, and is this iPhone on the same Wi-Fi?")
        case LinkError.refused:
            self.init(text: "The PC does not know this iPhone. Pair it again: Settings, Sync, Phones on the PC.")
        case LinkError.notAllowed:
            self.init(text: "ClipItTo may not use your Wi-Fi network. Allow it (Settings app, Apps, ClipItTo, Local Network), then try again.")
        case is CocoaError: self = .storage
        case is KeychainError: self.init(text: "The iPhone's Keychain did not answer. Try again.")
        default: self = .failed
        }
    }
}

@MainActor @Observable
final class Model {
    enum Sheet: Identifiable {
        case pair
        case copy(Row)
        case master(Row)
        case password(title: String, text: String)

        var id: String {
            switch self {
            case .pair: "pair"
            case .copy(let row): "copy \(row.id)"
            case .master(let row): "master \(row.id)"
            case .password: "password"
            }
        }
    }

    private static let askAgain: TimeInterval = 30
    private static let clearPasswordAfter: TimeInterval = 60
    private static let noMasterPassword = "clipitto-no-master-password" // PasswordKeeper::openPassword() on the PC

    private(set) var settings = Settings()
    private(set) var rows: [Row] = []
    private(set) var left = 0
    private(set) var problem: String?
    private(set) var doing: String?
    private(set) var isLoaded = false
    var sheet: Sheet?
    var notice: String?

    @ObservationIgnored private var store: Store?
    @ObservationIgnored private var vault: Vault?
    @ObservationIgnored private var hasCopies = false
    @ObservationIgnored private var lastAsked = Date.distantPast

    var isPaired: Bool { settings.pairing != nil }
    var isBusy: Bool { doing != nil }

    /// Each time the app comes to the front.
    func opened() async {
        if !isLoaded {
            do {
                let (store, settings, snapshot, rows) = try await Self.load()
                guard !isLoaded else { return }
                self.store = store
                self.settings = settings
                show(snapshot, rows)
                isLoaded = true
            } catch {
                problem = "The copies on this iPhone could not be read. Open the app again."
                return
            }
        }
        // Face ID ends in here too: not a reason to ask the PC again.
        if !settings.onlyByButton, Date.now.timeIntervalSince(lastAsked) > Self.askAgain { await sync() }
    }

    private nonisolated static func load() async throws -> (Store, Settings, Snapshot?, [Row]) {
        let store = try Store()
        let settings = try store.settings()
        let snapshot = settings.pairing == nil ? nil : store.copies()
        return (store, settings, snapshot, snapshot.map(Row.all) ?? [])
    }

    private func show(_ snapshot: Snapshot?, _ rows: [Row]) {
        self.rows = rows
        vault = snapshot?.vault
        left = snapshot?.left ?? 0
        hasCopies = snapshot != nil
    }

    func setOnlyByButton(_ on: Bool) {
        settings.onlyByButton = on
        save()
    }

    private func save() {
        do { try store?.save(settings) } catch { problem = Problem.storage.text }
    }

    // --- Pairing and sync

    func pair(_ code: PairingCode) async {
        await busy("Pairing…") { store in
            let request = Request(op: "pair", name: UIDevice.current.model)
            let shared = PhoneLink.pairingKey(code.secret)
            let (reply, address) = try await Self.ask(code.addresses, code.port, shared, request)
            guard let key = reply.key, let pc = reply.pc else { throw Problem.failed }
            // The replaced PC's copies: gone from the screen too, even if the fetch fails.
            show(nil, [])
            settings.pairing = nil
            try store.setSharedKey(key)
            settings.pairing = Pairing(pc: pc, addresses: [address] + code.addresses.filter { $0 != address }, port: code.port)
            try store.save(settings)
            try await fetch(store)
        }
    }

    func sync() async {
        guard isPaired else { return }
        await busy("Asking the PC…", fetch)
    }

    func forget() {
        guard let store, !isBusy else { return }
        settings.pairing = nil
        show(nil, [])
        problem = nil
        do { try store.forget(settings) } catch { problem = Problem(error).text }
    }

    /// Everything from the PC, when it changed.
    private func fetch(_ store: Store) async throws {
        guard let pairing = settings.pairing else { return }
        guard let shared = try store.sharedKey() else { throw Problem.keyLost }
        let request = Request(op: "sync", have: hasCopies ? pairing.fingerprint : "")
        let (reply, address) = try await Self.ask(pairing.addresses, pairing.port, shared, request)
        guard let pc = reply.pc, let others = reply.addresses, let fingerprint = reply.fingerprint else { throw Problem.failed }
        if let data = reply.data {
            show(data, try await Self.keep(data, store))
        }
        settings.pairing?.pc = pc
        settings.pairing?.addresses = [address] + others.filter { $0 != address }
        settings.pairing?.fingerprint = fingerprint
        settings.pairing?.lastSync = .now
        try store.save(settings)
    }

    private nonisolated static func keep(_ data: Snapshot, _ store: Store) async throws -> [Row] {
        try store.save(data)
        return Row.all(of: data)
    }

    private nonisolated static func ask(_ addresses: [String], _ port: UInt16, _ shared: Data, _ request: Request) async throws -> (Reply, String) {
        let (json, address) = try await Link.ask(addresses, port: port, shared: shared, request: JSONEncoder().encode(request))
        let reply = try JSONDecoder().decode(Reply.self, from: json)
        switch reply.error {
        case nil: return (reply, address)
        case "busy": throw Problem(text: "The PC is busy with its history. Try again in a moment.")
        case "keyring": throw Problem(text: "The PC could not keep this iPhone's key in its keyring.")
        default: throw Problem.failed
        }
    }

    private func busy(_ what: String, _ work: (Store) async throws -> Void) async {
        guard let store, !isBusy else { return }
        doing = what
        problem = nil
        do { try await work(store) } catch { problem = Problem(error).text }
        doing = nil
        lastAsked = .now
    }

    // --- One copy

    func open(_ row: Row) async {
        if row.copy.isPassword { await openPassword(row) } else { sheet = .copy(row) }
    }

    /// Face ID, Touch ID or the passcode first. The master password once, and after a change of it or of the passcode.
    private func openPassword(_ row: Row) async {
        guard let vault else { return }
        guard Keychain.hasPasscode else {
            notice = Problem.noPasscode.text
            return
        }
        do {
            if try await showPassword(row, vault) { return }
            if vault.open {
                try await unlock(row, with: Self.noMasterPassword)
            } else {
                sheet = .master(row)
            }
        } catch KeychainError.cancelled {
        } catch {
            notice = Problem(error).text
        }
    }

    /// Throws what to tell the user.
    func unlock(_ row: Row, with password: String) async throws {
        guard let vault else { return }
        guard try await Self.unwrap(vault, password) else { throw Problem.wrongPassword }
        do {
            _ = try await showPassword(row, vault) // asks at once: the key goes only through the Keychain
        } catch KeychainError.cancelled {
            sheet = nil
        }
    }

    private nonisolated static func unwrap(_ vault: Vault, _ password: String) async throws -> Bool {
        var typed = Data(password.precomposedStringWithCanonicalMapping.utf8) // as PasswordVault::passwordBytes() on the PC
        defer { typed.wipe() }
        guard var secret = PhoneLink.unwrapVault(password: typed, salt: vault.salt, blocks: vault.blocks, passes: vault.passes, wrapped: vault.wrapped)
        else { return false }
        defer { secret.wipe() }
        try Keychain.set(secret, service: Keychain.vault, account: vault.public.base64EncodedString())
        return true
    }

    /// false: the vault's key is not here, so the master password is needed.
    private func showPassword(_ row: Row, _ vault: Vault) async throws -> Bool {
        guard let sealed = row.copy.sealed, let text = try await Self.password(sealed, vault) else { return false }
        if UIApplication.shared.applicationState != .background { sheet = .password(title: row.title, text: text) }
        return true
    }

    private nonisolated static func password(_ sealed: Data, _ vault: Vault) async throws -> String? {
        guard var secret = try Keychain.key(service: Keychain.vault, account: vault.public.base64EncodedString()) else { return nil }
        defer { secret.wipe() } // the next password asks again
        guard var plain = PhoneLink.openSealed(sealed, secret: secret) else { throw Problem.damaged }
        defer { plain.wipe() }
        return String(decoding: plain, as: UTF8.self)
    }

    /// Never to the user's other devices (Universal Clipboard). iOS itself removes a password in time, with the app closed too.
    func toClipboard(_ text: String, isPassword: Bool) {
        var options: [UIPasteboard.OptionsKey: Any] = [.localOnly: true]
        if isPassword { options[.expirationDate] = Date.now.addingTimeInterval(Self.clearPasswordAfter) }
        UIPasteboard.general.setItems([[UTType.utf8PlainText.identifier: text]], options: options)
        sheet = nil
        notice = isPassword ? "Copied; leaves the clipboard in a minute" : "Copied"
    }

    func hidePassword() {
        if case .password = sheet { sheet = nil }
    }
}

extension Data {
    /// The best Swift can do: a copy that the system made stays until its memory is used again.
    mutating func wipe() { resetBytes(in: startIndex..<endIndex) }
}
