import Foundation
import LocalAuthentication

enum KeychainError: Error {
    case cancelled
    case failed(OSStatus)
}

/// Two kinds of keys, both on this iPhone only: never in iCloud or a backup that another device can read.
/// Not for the main thread: reading a vault key waits for the user.
enum Keychain {
    /// The key shared with the PC.
    static let link = "\(Bundle.main.bundleIdentifier!).link"
    /// The key of the PC's password vault, by the vault's public key. iOS hands it out only after Face ID, Touch ID or the
    /// passcode, each time, and deletes it when the passcode is turned off.
    static let vault = "\(Bundle.main.bundleIdentifier!).vault"

    static var hasPasscode: Bool { LAContext().canEvaluatePolicy(.deviceOwnerAuthentication, error: nil) }

    /// Replaces every key of `service`.
    static func set(_ key: Data, service: String, account: String) throws {
        remove(service)
        var item = query(service)
        item[kSecAttrAccount as String] = account
        item[kSecValueData as String] = key
        if service == vault {
            guard let access = SecAccessControlCreateWithFlags(nil, kSecAttrAccessibleWhenPasscodeSetThisDeviceOnly, .userPresence, nil)
            else { throw KeychainError.failed(errSecParam) }
            item[kSecAttrAccessControl as String] = access
        } else {
            item[kSecAttrAccessible as String] = kSecAttrAccessibleWhenUnlockedThisDeviceOnly
        }
        let status = SecItemAdd(item as CFDictionary, nil)
        guard status == errSecSuccess else { throw KeychainError.failed(status) }
    }

    /// nil: there is none.
    static func key(service: String, account: String) throws -> Data? {
        let context = LAContext()
        context.localizedReason = "Show the password"
        var item = query(service)
        item[kSecAttrAccount as String] = account
        item[kSecReturnData as String] = true
        item[kSecUseAuthenticationContext as String] = context
        var found: CFTypeRef?
        let status = SecItemCopyMatching(item as CFDictionary, &found)
        switch status {
        case errSecSuccess: return found as? Data
        case errSecItemNotFound: return nil
        case errSecUserCanceled, errSecAuthFailed: throw KeychainError.cancelled
        default: throw KeychainError.failed(status)
        }
    }

    static func remove(_ service: String) {
        SecItemDelete(query(service) as CFDictionary)
    }

    private static func query(_ service: String) -> [String: Any] {
        [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: service]
    }
}
