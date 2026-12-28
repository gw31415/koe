import Foundation
import Darwin

@main
struct ConfigTests {
    @MainActor static func main() async throws {
        let root = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: root) }
        setenv("HOME", root.path, 1)
        setenv("XDG_CONFIG_HOME", root.appending(path: "custom").path, 1)
        let driver = root.appending(path: "Koe.driver")
        let contents = driver.appending(path: "Contents")
        try FileManager.default.createDirectory(at: contents.appending(path: "MacOS"), withIntermediateDirectories: true)
        precondition(!Engine.hasCurrentDriver(at: driver.path))
        try FileManager.default.createSymbolicLink(at: contents.appending(path: "MacOS/Koe"), withDestinationURL: URL(fileURLWithPath: "/usr/bin/true"))
        for version in ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14"] {
            let plist = try PropertyListSerialization.data(fromPropertyList: ["CFBundleVersion": version], format: .xml, options: 0)
            try plist.write(to: contents.appending(path: "Info.plist"))
            precondition(Engine.hasCurrentDriver(at: driver.path) == (version == "14"))
        }
        let engine = Engine()
        precondition(engine.file!.path == root.appending(path: "custom/koe/config.toml").path)
        engine.set(0, 3.5)
        engine.set(1, -2)
        engine.save()
        engine.set(0, 0)
        engine.reload()
        precondition(engine.pitch == 3.5 && engine.formant == -2)
        let local = root.appending(path: ".config/koe")
        try FileManager.default.createDirectory(at: local, withIntermediateDirectories: true)
        precondition(engine.file!.path == local.appending(path: "config.toml").path)
        engine.reload()
        precondition(engine.pitch == 0 && engine.formant == 0)
        try "pitch = +2.75 # test\nformant = -1e1".write(to: engine.file!, atomically: true, encoding: .utf8)
        engine.reload()
        precondition(engine.pitch == 2.75 && engine.formant == -10)
        for bad in ["pitch=13", "formant=nan", "pitch=2\npitch=1", "other=0", "pitch=3."] {
            try bad.write(to: engine.file!, atomically: true, encoding: .utf8)
            engine.reload()
            precondition(engine.issue != nil && engine.pitch == 2.75 && engine.formant == -10)
            engine.issue = nil
        }
        precondition(Router.owner { request in
            precondition(request.op == "provider.ui_status" && request.args.uid == "Koe_UID")
            precondition(request.args.provider == "dev.amas.koe")
            return Data(#"{"ok":true,"data":{"available":true,"discovering":false}}"#.utf8)
        } == .managed)
        precondition(Router.owner { _ in Data(#"{"ok":true,"data":{"available":false,"discovering":false}}"#.utf8) } == .standalone)
        precondition(Router.owner { _ in Data(#"{"ok":true,"data":{"available":false,"discovering":true}}"#.utf8) } == .discovering)
        precondition(Router.owner { _ in Data(#"{"ok":false,"error":{"message":"ambiguous"}}"#.utf8) } == .unknown)
        for login in [false, true] {
            var launch = Handoff.Launch(login: login)
            precondition(launch.observe(.standalone) == .discovering)
            precondition(launch.observe(.discovering) == .discovering)
            precondition(launch.observe(.managed) == .managed)
            precondition(launch.takePresentation() == !login)
            precondition(!launch.takePresentation())
            var first = Handoff.Launch(login: login)
            for _ in 0..<2 { precondition(first.observe(.standalone) == .discovering) }
            precondition(first.observe(.standalone) == .standalone)
            precondition(first.takePresentation() == !login)
            precondition(first.observe(.managed) == .managed)
            precondition(!first.takePresentation())
        }
        for mode in ["busy", "pending", "standalone"] {
            for idle in [false, true] {
                var handoffs = 0
                let check = Handoff.probe(values: ["pitch": 2, "formant": 3], isIdle: { _ in idle }) { request, pid in
                    pid = 42
                    precondition(request.args.uid == "Koe_UID")
                    let delegated = request.op == "provider.control_handoff"
                    if delegated {
                        precondition(request.args.params?["pitch"] == 2 && request.args.owner_epoch == "session")
                        handoffs += 1
                    }
                    return try JSONSerialization.data(withJSONObject: ["ok":true, "data":[
                        "uid":"Koe_UID", "owner_epoch":"session", "mode":mode, "owned":mode == "standalone",
                        "delegated":delegated, "params":["pitch":1, "formant":2], "revision":"default"]])
                }
                precondition(check?.idle == (mode == "busy" && idle))
                precondition(handoffs == (mode == "busy" ? 1 : 0))
                precondition(check?.state.owned == (mode == "standalone"))
            }
        }
        precondition(Router.owner { _ in throw POSIXError(.ENOENT) } == .standalone)
        precondition(Router.owner { _ in throw POSIXError(.ECONNREFUSED) } == .standalone)
        precondition(Router.owner { _ in throw POSIXError(.ETIMEDOUT) } == .unknown)
        precondition(Router.owner { _ in Data("invalid".utf8) } == .unknown)
        let client = Engine(processor: "voice_fx") { request in
            precondition(request.if_revision == (request.op == "processor.get" ? nil : 12))
            switch request.op {
            case "processor.reset":
                return .init(ok: false, data: nil, error: .init(message: "scene unavailable"), revision: 12)
            default:
                let live = request.op == "processor.set"
                if live { precondition(request.args.selection_generation == 7) }
                return .init(ok: true, data: .init(id: "voice_fx", healthy: true, active: live,
                    reason: live ? nil : "paused", params: ["pitch": request.args.set?["pitch"] ?? 1, "formant": 0],
                    scene: "desk", selection_generation: 7), error: nil, revision: 12)
            }
        }
        precondition(!client.canSave && !client.canReload)
        client.start()
        for _ in 0..<100 where !client.connected { try await Task.sleep(for: .milliseconds(5)) }
        precondition(client.connected && !client.live && client.reason == "paused")
        client.save()
        client.set(0, 4)
        for _ in 0..<100 where !client.live { try await Task.sleep(for: .milliseconds(5)) }
        precondition(client.live && client.issue == nil && client.pitch == 4)
        client.issue = nil
        client.reload()
        for _ in 0..<100 where client.issue == nil { try await Task.sleep(for: .milliseconds(5)) }
        precondition(client.live && client.issue == "scene unavailable" && client.pitch == 4)
        precondition(client.successfulSaves == 0)
        client.stop()
        let stale = Engine(processor: "voice_fx") { request in
            if request.op == "processor.reset" {
                precondition(request.if_revision == 12 && request.args.selection_generation == 7)
                return .init(ok: false, data: nil, error: .init(message: "revision mismatch", code: "conflict"), revision: 13)
            }
            precondition(request.op == "processor.get" && request.if_revision == nil)
            return .init(ok: true, data: .init(id: "voice_fx", healthy: true, active: true,
                reason: nil, params: ["pitch": 1, "formant": 1], scene: "desk", selection_generation: 7), error: nil, revision: 12)
        }
        var conflicts = [String]()
        stale.reportIssue = { conflicts.append($0) }
        stale.start()
        for _ in 0..<100 where !stale.connected { try await Task.sleep(for: .milliseconds(5)) }
        stale.reload()
        for _ in 0..<100 where conflicts.isEmpty { try await Task.sleep(for: .milliseconds(5)) }
        precondition(stale.successfulSaves == 0 && conflicts.count == 1 && conflicts[0].contains("設定が変更"))
        stale.stop()
        // Coalesced drag edits stay temporary until reset.
        let drag = Engine(processor: "voice_fx") { request in
            let revision: UInt64
            let pitch: Float
            switch (request.op, request.if_revision) {
            case ("processor.get", nil): revision = 21; pitch = 0
            case ("processor.set", 21):
                precondition(request.args.set?["pitch"] == 1)
                revision = 22; pitch = 1
            case ("processor.set", 22):
                precondition(request.args.set?["pitch"] == 5)
                revision = 23; pitch = 5
            case ("processor.reset", 23): revision = 24; pitch = 0
            default: fatalError("out-of-order drag/reset")
            }
            return .init(ok: true, data: .init(id: "voice_fx", healthy: true, active: true,
                reason: nil, params: ["pitch": pitch, "formant": Float(revision - 21)], scene: "desk", selection_generation: 7),
                error: nil, revision: revision)
        }
        drag.start()
        for _ in 0..<100 where !drag.connected { try await Task.sleep(for: .milliseconds(5)) }
        for i in 1...5 { drag.set(0, Float(i)) }
        for _ in 0..<100 where drag.formant != 2 { try await Task.sleep(for: .milliseconds(5)) }
        precondition(!drag.canSave && drag.pitch == 5)
        drag.reload()
        for _ in 0..<100 where drag.pitch != 0 { try await Task.sleep(for: .milliseconds(5)) }
        precondition(drag.pitch == 0 && drag.successfulSaves == 0)
        drag.stop()
        print("Config and router tests passed")
    }
}
