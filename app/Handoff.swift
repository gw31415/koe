#if canImport(KoeUI)
import KoeUI
#endif
import CoreAudio
import Foundation

// Never use a timer expiry as evidence of silence. A running device can be
// released only when every client using either direction is the owning host.
enum Handoff {
    struct Launch {
        private var reveal: Bool
        private var absent = 0

        init(login: Bool) { reveal = !login }

        // Give simultaneous login jobs a chance to publish their socket.
        // Once the standalone menu has been shown, a later transfer is silent.
        mutating func observe(_ owner: Router.Owner) -> Router.Owner {
            if owner != .standalone { absent = 0; return owner }
            absent += 1
            return absent < 3 ? .discovering : .standalone
        }

        mutating func takePresentation() -> Bool {
            defer { reveal = false }
            return reveal
        }
    }

    static func idle(host: pid_t) -> Bool {
        let system = AudioObjectID(kAudioObjectSystemObject)
        var address = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyTranslateUIDToDevice,
            mScope: kAudioObjectPropertyScopeGlobal, mElement: kAudioObjectPropertyElementMain)
        var uid = "Koe_UID" as CFString
        var device: AudioObjectID = 0
        var size: UInt32 = 4
        guard host > 0, withUnsafePointer(to: &uid, {
            AudioObjectGetPropertyData(system, &address, UInt32(MemoryLayout<CFString>.size), $0, &size, &device)
        }) == noErr, device != 0 else { return false }

        func read(_ object: AudioObjectID, _ selector: UInt32,
                  _ scope: UInt32 = kAudioObjectPropertyScopeGlobal) -> [UInt32]? {
            var key = AudioObjectPropertyAddress(mSelector: selector, mScope: scope, mElement: 0)
            var bytes: UInt32 = 0
            guard AudioObjectGetPropertyDataSize(object, &key, 0, nil, &bytes) == noErr,
                  bytes <= 65536, bytes % 4 == 0 else { return nil }
            if bytes == 0 { return [] }
            var values = Array(repeating: UInt32(0), count: Int(bytes / 4))
            guard AudioObjectGetPropertyData(object, &key, 0, nil, &bytes, &values) == noErr,
                  bytes == values.count * 4 else { return nil }
            return values
        }
        guard let running = read(device, kAudioDevicePropertyDeviceIsRunning)?.first else { return false }
        if running == 0 { return true }
        guard let processes = read(system, kAudioHardwarePropertyProcessObjectList) else { return false }
        var seen = false
        for process in processes {
            for (selector, scope) in [(kAudioProcessPropertyIsRunningInput, kAudioObjectPropertyScopeInput),
                                      (kAudioProcessPropertyIsRunningOutput, kAudioObjectPropertyScopeOutput)] {
                guard let active = read(process, selector)?.first else { return false }
                if active == 0 { continue }
                guard let devices = read(process, kAudioProcessPropertyDevices, scope) else { return false }
                if devices.contains(device) {
                    guard read(process, kAudioProcessPropertyPID)?.first == UInt32(host) else { return false }
                    seen = true
                }
            }
        }
        return seen
    }

    struct Result {
        let state: Router.Control
        let idle: Bool
    }

    static func probe(values: [String: Float]?, isIdle: (pid_t) -> Bool = idle,
                      transport: (Router.Request, inout pid_t) throws -> Data = Router.exchangeWithPeer) -> Result? {
        var host: pid_t = 0
        guard let reply = try? Router.control(using: { try transport($0, &host) }),
              reply.ok, let status = reply.data, status.valid else { return nil }
        guard status.mode == "busy", !status.owned, let values else {
            return Result(state: status, idle: false)
        }
        let peer = host
        guard let ack = try? Router.control("handoff", epoch: status.owner_epoch, values: values,
                                            using: { try transport($0, &host) }),
              host == peer, ack.ok, let next = ack.data, next.valid,
              next.owner_epoch == status.owner_epoch else { return nil }
        return Result(state: next, idle: next.mode == "busy" && next.delegated == true && isIdle(host))
    }
}
