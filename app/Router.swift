import Foundation
import Darwin

// Bounded, single-request Unix socket transport. Called off the main actor.
// The daemon owns HAL control. No shared PCM, config writes or helper startup.
package enum Router {
    package struct Request: Encodable, Sendable {
        struct Args: Encodable, Sendable {
            let id: String?
            let selection_generation: UInt64?
            let set: [String: Float]?
            var uid: String?
            var provider: String?
            var owner_epoch: String?
            var revision: String?
            var params: [String: Float]?
        }
        let api_version = 1
        let op: String
        let args: Args
        var if_revision: UInt64? = nil
    }

    struct Response: Decodable, Sendable {
        struct State: Decodable, Sendable {
            let id: String
            let healthy: Bool
            let active: Bool
            let reason: String?
            let params: [String: Float]
            let scene: String?
            let selection_generation: UInt64
        }
        struct Problem: Decodable, Sendable {
            let message: String
            var code: String? = nil
        }
        let ok: Bool
        let data: State?
        let error: Problem?
        let revision: UInt64
    }

    static func send(_ request: Request) throws -> Response {
        try JSONDecoder().decode(Response.self, from: exchange(request))
    }

    package enum Owner: Equatable, Sendable {
        case standalone, managed, discovering, unknown
    }

    package struct Reply<T: Decodable>: Decodable {
        package let ok: Bool
        package let data: T?
        let error: Response.Problem?
    }
    struct UI: Decodable {
        let available: Bool
        let discovering: Bool
        let opened: Bool?
    }
    package struct Control: Decodable, Sendable {
        let uid: String
        package let owner_epoch: String
        package let mode: String
        package let owned: Bool
        package let delegated: Bool?
        let error: String?
        let processor_id: String?
        package let params: [String: Float]
        let revision: String
        package var valid: Bool {
            uid == "Koe_UID" && !owner_epoch.isEmpty &&
                ["pitch","formant"].allSatisfy { abs(params[$0] ?? .infinity) <= 12 }
        }
        var standalone: Bool {
            valid && processor_id == nil && ((mode == "standalone" && owned) ||
                (mode == "busy" && delegated == true))
        }
    }

    static func ui(_ op: String, using transport: (Request) throws -> Data = exchange) throws -> UI {
        let request = Request(op: "provider." + op, args: .init(id: nil, selection_generation: nil,
            set: nil, uid: "Koe_UID", provider: "dev.amas.koe"))
        let result = try JSONDecoder().decode(Reply<UI>.self, from: transport(request))
        guard result.ok, let ui = result.data else { throw POSIXError(.EPROTO) }
        return ui
    }

    package static func owner(using transport: (Request) throws -> Data = exchange) -> Owner {
        do {
            let state = try ui("ui_status", using: transport)
            if state.discovering { return .discovering }
            return state.available ? .managed : .standalone
        } catch let e as POSIXError where e.code == .ENOENT || e.code == .ECONNREFUSED {
            return .standalone
        } catch { return .unknown }
    }

    package static func openPanel() -> Bool {
        (try? ui("open_ui").opened) == true
    }

    package static func control(_ op: String = "status", epoch: String? = nil,
                        revision: String? = nil, values: [String: Float]? = nil,
                        using transport: (Request) throws -> Data = exchange) throws -> Reply<Control> {
        let request = Request(op: "provider.control_" + op, args: .init(
            id: nil, selection_generation: nil, set: op == "set" ? values : nil,
            uid: "Koe_UID", owner_epoch: epoch, revision: revision,
            params: op == "handoff" ? values : nil))
        return try JSONDecoder().decode(Reply<Control>.self, from: transport(request))
    }

    package static func exchange(_ request: Request) throws -> Data {
        var peer: pid_t = 0
        return try exchangeWithPeer(request, peer: &peer)
    }

    package static func exchangeWithPeer(_ request: Request, peer: inout pid_t) throws -> Data {
        let base = ProcessInfo.processInfo.environment["AUDIOROUTER_HOME"]
            .map { URL(fileURLWithPath: $0).appending(path: "state") }
            ?? FileManager.default.homeDirectoryForCurrentUser.appending(path: "Library/Application Support/AudioRouter")
        let path = base.appending(path: "control.sock").path.utf8CString
        var address = sockaddr_un()
        address.sun_family = sa_family_t(AF_UNIX)
        address.sun_len = UInt8(MemoryLayout<sockaddr_un>.size)
        guard path.count <= MemoryLayout.size(ofValue: address.sun_path) else { throw POSIXError(.ENAMETOOLONG) }
        withUnsafeMutableBytes(of: &address.sun_path) { $0.copyBytes(from: path.map { UInt8(bitPattern: $0) }) }
        let fd = socket(AF_UNIX, SOCK_STREAM, 0)
        guard fd >= 0 else { throw POSIXError(.ENOTCONN) }
        defer { close(fd) }
        var timeout = timeval(tv_sec: 2, tv_usec: 0)
        var on: Int32 = 1
        guard setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, 4) == 0,
              setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, socklen_t(MemoryLayout<timeval>.size)) == 0,
              setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, socklen_t(MemoryLayout<timeval>.size)) == 0 else { throw POSIXError(.ENOTCONN) }
        guard withUnsafePointer(to: &address, { pointer in
                  pointer.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                      connect(fd, $0, socklen_t(MemoryLayout<sockaddr_un>.size))
                  }
              }) == 0 else { throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .ENOTCONN) }
        var uid: uid_t = 0, gid: gid_t = 0
        guard getpeereid(fd, &uid, &gid) == 0, uid == geteuid() else { throw POSIXError(.EACCES) }
        var length = socklen_t(MemoryLayout<pid_t>.size)
        guard getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &peer, &length) == 0 else { throw POSIXError(.EACCES) }
        var packet = try JSONEncoder().encode(request)
        packet.append(10)
        try packet.withUnsafeBytes { bytes in
            var offset = 0
            while offset < bytes.count {
                let n = write(fd, bytes.baseAddress!.advanced(by: offset), bytes.count - offset)
                guard n > 0 else { throw POSIXError(.EPIPE) }
                offset += n
            }
        }
        var data = Data()
        var buffer = [UInt8](repeating: 0, count: 4096)
        while data.count < 262144 {
            let n = read(fd, &buffer, buffer.count)
            guard n > 0 else { throw POSIXError(.EPIPE) }
            let bytes = buffer.prefix(n)
            data.append(contentsOf: bytes.prefix { $0 != 10 })
            if bytes.contains(10) { return data }
        }
        throw POSIXError(.EMSGSIZE)
    }
}
