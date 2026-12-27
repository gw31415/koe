#if KOE_EMBEDDED
import SwiftUI

private let deviceUID = "Koe_UID"

private enum BindingState: Equatable {
    case unavailable, standalone, managed(String)

    init(_ fields: [String: Any]) {
        self = .unavailable
        guard fields["uid"] as? String == deviceUID, fields["provider_id"] as? String == "dev.amas.koe",
              let row = fields["device"] as? [String: Any], row["uid"] as? String == deviceUID else { return }
        if fields["processor_id"] is NSNull {
            self = .standalone
        } else if let id = fields["processor_id"] as? String, !id.isEmpty {
            self = .managed(id)
        }
    }
}

@MainActor
private final class EmbeddedPanel {
    let host = NSHostingView(rootView: AnyView(Color.clear))
    private var binding: BindingState = .unavailable
    private var client: Engine?
    private var poll: Task<Void, Never>?

    private let emit: DeviceEmit?
    private let context: UnsafeMutableRawPointer?

    init(parent: NSView, emit: DeviceEmit?, context: UnsafeMutableRawPointer?) {
        self.emit = emit
        self.context = context
        host.sizingOptions = []
        host.wantsLayer = true
        host.layer?.masksToBounds = true
        host.isHidden = true
        parent.addSubview(host, positioned: .above, relativeTo: nil)
    }

    func update(_ json: UnsafePointer<CChar>?) {
        let fields = json.flatMap { String(validatingCString: $0) }.flatMap {
            try? JSONSerialization.jsonObject(with: Data($0.utf8)) as? [String: Any]
        } ?? [:]
        let next = BindingState(fields)
        guard next != binding else { return }
        stop()
        binding = next
        let engine: Engine
        switch next {
        case .unavailable:
            host.rootView = AnyView(Color.clear)
            return
        case .standalone:
            engine = Engine(remoteStandalone: ())
        case .managed(let id):
            engine = Engine(processor: id) { try Router.send($0) }
        }
        engine.sync()
        poll = Task { [weak engine] in
            while !Task.isCancelled {
                do { try await Task.sleep(for: .milliseconds(150)) } catch { return }
                guard !Task.isCancelled, let engine else { return }
                engine.sync()
            }
        }
        client = engine
        engine.reportIssue = { [weak self] in self?.report($0) }
        host.rootView = AnyView(Panel(engine: engine).id(ObjectIdentifier(engine))
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top))
    }

    private func report(_ message: String) {
        guard let emit, let data = try? JSONSerialization.data(withJSONObject:
            ["op": "error", "uid": deviceUID, "message": message]) else { return }
        String(decoding: data, as: UTF8.self).withCString { emit(context, $0) }
    }

    private func stop() {
        poll?.cancel()
        poll = nil
        client?.reportIssue = nil
        client?.stop()
        client = nil
    }

    func close() {
        // Let queued dial edits drain without touching the released host.
        client?.reportIssue = nil
        poll?.cancel()
        host.removeFromSuperview()
    }
}

public typealias DeviceEmit = @convention(c) (UnsafeMutableRawPointer?, UnsafePointer<CChar>?) -> Void

@_cdecl("audio_device_ui_create_v1")
@MainActor public func createPanel(_ ptr: UnsafeMutableRawPointer?, _ uid: UnsafePointer<CChar>?,
                                   _ emit: DeviceEmit?, _ context: UnsafeMutableRawPointer?) -> UnsafeMutableRawPointer? {
    guard Thread.isMainThread, let ptr, let uid, String(validatingCString: uid) == deviceUID else { return nil }
    let parent = Unmanaged<NSView>.fromOpaque(ptr).takeUnretainedValue()
    return Unmanaged.passRetained(EmbeddedPanel(parent: parent, emit: emit, context: context)).toOpaque()
}

@_cdecl("audio_device_ui_update_v1")
@MainActor public func updatePanel(_ handle: UnsafeMutableRawPointer?, _ json: UnsafePointer<CChar>?) {
    guard Thread.isMainThread, let handle else { return }
    Unmanaged<EmbeddedPanel>.fromOpaque(handle).takeUnretainedValue().update(json)
}

@_cdecl("audio_device_ui_frame_v1")
@MainActor public func framePanel(_ handle: UnsafeMutableRawPointer?, _ x: Double, _ y: Double, _ width: Double, _ height: Double) {
    guard Thread.isMainThread, let handle else { return }
    let host = Unmanaged<EmbeddedPanel>.fromOpaque(handle).takeUnretainedValue().host
    guard let parent = host.superview else { return }
    let b = parent.bounds
    guard x.isFinite, y.isFinite, width.isFinite, height.isFinite, width > 0, height > 0 else {
        host.isHidden = true
        return
    }
    let frame = NSRect(x: b.minX + x, y: parent.isFlipped ? b.minY + y : b.maxY - y - height, width: width, height: height)
    if host.frame != frame { host.frame = frame }
    let visible = frame.intersection(b)
    host.isHidden = visible.isEmpty
    if !visible.isEmpty && visible != frame {
        let mask = CAShapeLayer()
        mask.path = CGPath(rect: host.convert(visible, from: parent), transform: nil)
        host.layer?.mask = mask
    } else { host.layer?.mask = nil }
}

@_cdecl("audio_device_ui_destroy_v1")
@MainActor public func destroyPanel(_ handle: UnsafeMutableRawPointer?) {
    guard Thread.isMainThread, let handle else { return }
    Unmanaged<EmbeddedPanel>.fromOpaque(handle).takeRetainedValue().close()
}
#endif
