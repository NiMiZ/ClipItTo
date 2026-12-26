import Foundation
import Network

/// An IPv4 address of a private network, written as numbers: no name is looked up and nothing goes to the internet.
struct HomeAddress {
    let bytes: [UInt8]

    init?(_ text: String) {
        let parts = text.split(separator: ".", omittingEmptySubsequences: false).map { UInt8($0) }
        guard parts.count == 4, !parts.contains(nil) else { return nil }
        self.init(bytes: parts.compactMap { $0 })
    }

    init?(bytes: [UInt8]) {
        let (a, b) = (bytes[0], bytes[1])
        guard a == 10 || (a == 172 && (16...31).contains(b)) || (a == 192 && b == 168) || (a == 169 && b == 254) else { return nil }
        self.bytes = bytes
    }

    init?(_ address: in_addr) { self.init(bytes: withUnsafeBytes(of: address.s_addr) { Array($0) }) }

    var text: String { bytes.map(String.init).joined(separator: ".") }
    var inAddr: in_addr { in_addr(s_addr: bytes.withUnsafeBytes { $0.loadUnaligned(as: in_addr_t.self) }) }
}

enum LinkError: Error {
    case notFound
    case refused // the PC is there, but it does not know this iPhone (any more)
    case notAllowed // the user has not let the app use the local network
    case damaged
}

/// One request to the PC and its reply, encrypted (src/phonelink/PhoneLink.h).
enum Link {
    private static let connectSeconds = 1.5
    private static let permissionSeconds = 30.0
    private static let answerSeconds = 30.0
    private static let findSeconds = 1.5
    private static let helloAnswerSize = 64
    private static let maxReply = 32 * 1024 * 1024

    static func randomBytes(_ count: Int) -> Data {
        var generator = SystemRandomNumberGenerator() // the system's secure one
        return Data((0..<count).map { _ in UInt8.random(in: .min ... .max, using: &generator) })
    }

    /// Tries the known addresses, then asks the network. Returns the reply and the address that answered.
    /// `isFirst`: iOS may be asking the user about the local network, so it waits for the answer.
    static func ask(_ addresses: [String], port: UInt16, shared: Data, request: Data, isFirst: Bool = false) async throws -> (Data, String) {
        var failure = LinkError.notFound
        for address in addresses.compactMap(HomeAddress.init) {
            do {
                return (try await exchange(address, port, shared, request, isFirst), address.text)
            } catch let error as LinkError {
                if case .notAllowed = error { throw error }
                // Another device can have the PC's former address: its "no" is not the PC's.
                if case .refused = failure { continue }
                failure = error
            }
        }
        if let found = await find(port: port, shared: shared) {
            return (try await exchange(found, port, shared, request, false), found.text)
        }
        throw failure
    }

    private static func exchange(_ address: HomeAddress, _ port: UInt16, _ shared: Data, _ request: Data, _ isFirst: Bool) async throws -> Data {
        let connection = Connection(address, port)
        defer { connection.close() }
        try await connection.open(within: connectSeconds, waitForPermission: isFirst ? permissionSeconds : 0)
        connection.close(after: answerSeconds)
        let ephemeral = randomBytes(32)
        let answer: Data
        do {
            try await connection.send(PhoneLink.hello(shared: shared, ephemeral: ephemeral))
            answer = try await connection.read(helloAnswerSize)
        } catch {
            throw connection.isExpired ? LinkError.notFound : LinkError.refused // closed without a word
        }
        guard let channel = PhoneLink.finish(answer, shared: shared, ephemeral: ephemeral) else { throw LinkError.refused }
        let sealed = channel.seal(request)
        try await connection.send(withUnsafeBytes(of: UInt32(sealed.count).bigEndian) { Data($0) } + sealed)
        let size = try await connection.read(4).reduce(0) { $0 << 8 | Int($1) }
        guard (16...maxReply).contains(size) else { throw LinkError.damaged }
        guard let plain = channel.open(try await connection.read(size)) else { throw LinkError.damaged }
        return plain
    }

    // --- The PC's address has changed

    /// Asks every address of the home network: a broadcast needs a permission that Apple grants on request. Only this PC can
    /// read the question and answer it.
    static func find(port: UInt16, shared: Data) async -> HomeAddress? {
        await withCheckedContinuation { done in
            DispatchQueue.global(qos: .userInitiated).async { done.resume(returning: findBlocking(port, shared)) }
        }
    }

    private static func findBlocking(_ port: UInt16, _ shared: Data) -> HomeAddress? {
        let fd = socket(AF_INET, SOCK_DGRAM, 0)
        guard fd >= 0 else { return nil }
        defer { Darwin.close(fd) }
        let nonce = randomBytes(16)
        let question = [UInt8](PhoneLink.findMessage(shared: shared, nonce: nonce))
        for address in neighbours() {
            var to = sockaddr_in()
            to.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
            to.sin_family = sa_family_t(AF_INET)
            to.sin_port = port.bigEndian
            to.sin_addr = address.inAddr
            _ = withUnsafePointer(to: &to) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    sendto(fd, question, question.count, 0, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
                }
            }
            usleep(1000) // all at once would overflow the queue
        }
        let end = Date.now.addingTimeInterval(findSeconds)
        var buffer = [UInt8](repeating: 0, count: 64)
        while end > .now {
            var waiting = pollfd(fd: fd, events: Int16(POLLIN), revents: 0)
            guard poll(&waiting, 1, Int32(max(1, end.timeIntervalSinceNow * 1000))) > 0 else { return nil }
            var from = sockaddr_in()
            var length = socklen_t(MemoryLayout<sockaddr_in>.size)
            let count = withUnsafeMutablePointer(to: &from) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { recvfrom(fd, &buffer, buffer.count, 0, $0, &length) }
            }
            if count > 0, let address = HomeAddress(from.sin_addr),
               PhoneLink.isHere(Data(buffer[..<count]), shared: shared, nonce: nonce) {
                return address
            }
        }
        return nil
    }

    /// The addresses of the network that `own` is in, at most the 254 around it. With itself: that is the PC in the simulator.
    static func neighbours(of own: HomeAddress, mask: [UInt8]) -> [HomeAddress] {
        (UInt8(1)...254).compactMap { last in
            let bytes = Array(own.bytes[..<3]) + [last]
            let isInside = bytes.indices.allSatisfy { (bytes[$0] ^ own.bytes[$0]) & mask[$0] == 0 }
            return isInside ? HomeAddress(bytes: bytes) : nil
        }
    }

    private static func neighbours() -> [HomeAddress] {
        var first: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&first) == 0 else { return [] }
        defer { freeifaddrs(first) }
        var out: [HomeAddress] = []
        var next = first
        while let interface = next?.pointee {
            next = interface.ifa_next
            guard let address = interface.ifa_addr, address.pointee.sa_family == sa_family_t(AF_INET), let mask = interface.ifa_netmask,
                  String(cString: interface.ifa_name).hasPrefix("en"), let own = HomeAddress(ipv4(address)) else { continue }
            out += neighbours(of: own, mask: withUnsafeBytes(of: ipv4(mask).s_addr) { Array($0) })
        }
        return out
    }

    private static func ipv4(_ address: UnsafeMutablePointer<sockaddr>) -> in_addr {
        address.withMemoryRebound(to: sockaddr_in.self, capacity: 1) { $0.pointee.sin_addr }
    }
}

/// A TCP connection to one address, over Wi-Fi or cable only.
private final class Connection: @unchecked Sendable { // everything mutable is used on `queue`
    private let connection: NWConnection
    private let queue = DispatchQueue(label: "clipitto.link")
    private var opening: CheckedContinuation<Void, Error>?
    private var waitsForPermission = false
    private var expired = false

    var isExpired: Bool { queue.sync { expired } }

    init(_ address: HomeAddress, _ port: UInt16) {
        let parameters = NWParameters.tcp
        parameters.prohibitedInterfaceTypes = [.cellular] // a mobile network has such addresses too
        parameters.preferNoProxies = true
        connection = NWConnection(host: .ipv4(IPv4Address(Data(address.bytes))!), port: NWEndpoint.Port(rawValue: port)!, using: parameters)
    }

    private var isNotAllowed: Bool { connection.currentPath?.unsatisfiedReason == .localNetworkDenied } // also while iOS still asks

    func open(within seconds: Double, waitForPermission permission: Double) async throws {
        try await withCheckedThrowingContinuation { (done: CheckedContinuation<Void, Error>) in
            queue.async { [self] in
                opening = done
                waitsForPermission = permission > 0
                connection.stateUpdateHandler = { [weak self] in self?.changed($0) }
                connection.start(queue: queue)
                queue.asyncAfter(deadline: .now() + seconds) { [weak self] in
                    guard let self, !(waitsForPermission && isNotAllowed) else { return }
                    opened(.notFound)
                }
                queue.asyncAfter(deadline: .now() + seconds + permission) { [weak self] in
                    guard let self else { return }
                    opened(isNotAllowed ? .notAllowed : .notFound)
                }
            }
        }
    }

    private func changed(_ state: NWConnection.State) {
        switch state {
        case .ready: opened(nil)
        case .waiting where isNotAllowed: if !waitsForPermission { opened(.notAllowed) } // iOS tries again once it is allowed
        case .waiting, .failed, .cancelled: opened(.notFound)
        default: break
        }
    }

    private func opened(_ error: LinkError?) {
        guard let done = opening else { return }
        opening = nil
        if let error { done.resume(throwing: error) } else { done.resume() }
    }

    func close() { connection.cancel() } // whoever waits gets an error

    func close(after seconds: Double) {
        queue.asyncAfter(deadline: .now() + seconds) { [weak self] in
            self?.expired = true
            self?.close()
        }
    }

    func send(_ data: Data) async throws {
        try await withCheckedThrowingContinuation { (done: CheckedContinuation<Void, Error>) in
            connection.send(content: data, completion: .contentProcessed { error in
                if error != nil { done.resume(throwing: LinkError.notFound) } else { done.resume() }
            })
        }
    }

    func read(_ count: Int) async throws -> Data {
        var out = Data()
        while out.count < count {
            out += try await readSome(upTo: min(count - out.count, 256 * 1024))
        }
        return out
    }

    private func readSome(upTo most: Int) async throws -> Data {
        try await withCheckedThrowingContinuation { done in
            connection.receive(minimumIncompleteLength: 1, maximumLength: most) { data, _, _, _ in
                if let data, !data.isEmpty { done.resume(returning: data) } else { done.resume(throwing: LinkError.notFound) }
            }
        }
    }
}
