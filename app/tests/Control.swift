import Foundation

// Run only against the private socket created by control.py.
@main struct ControlTests {
    @MainActor static func main() async throws {
        precondition(getenv("AUDIOROUTER_HOME") != nil)
        let panel = Engine(remoteStandalone: ())
        let wait: (@MainActor () -> Bool) async throws -> Void = { predicate in
            for _ in 0..<300 {
                if predicate() { return }
                try await Task.sleep(for: .milliseconds(5))
            }
            preconditionFailure("Timed out waiting for control reply")
        }
        panel.sync()
        try await wait { panel.connected }
        precondition(panel.pitch == 2 && panel.formant == 1)
        panel.set(0, 4)
        panel.save()
        try await wait { panel.successfulSaves == 1 }
        panel.set(0, 5)
        panel.reload()
        try await wait { panel.pitch == 4 }
        panel.sync()
        try await wait { !panel.connected }
        panel.save()
        panel.stop()
        print("Unbound dial, save, reset and ownership transition passed")
    }
}
