import Foundation
import Darwin

@main
struct ConfigTests {
    @MainActor static func main() throws {
        let root = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: root) }
        setenv("HOME", root.path, 1)
        setenv("XDG_CONFIG_HOME", root.appending(path: "custom").path, 1)
        let driver = root.appending(path: "Koe.driver")
        let contents = driver.appending(path: "Contents")
        try FileManager.default.createDirectory(at: contents.appending(path: "MacOS"), withIntermediateDirectories: true)
        precondition(!Engine.hasCurrentDriver(at: driver.path))
        try FileManager.default.createSymbolicLink(at: contents.appending(path: "MacOS/Koe"), withDestinationURL: URL(fileURLWithPath: "/usr/bin/true"))
        for version in ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12"] {
            let plist = try PropertyListSerialization.data(fromPropertyList: ["CFBundleVersion": version], format: .xml, options: 0)
            try plist.write(to: contents.appending(path: "Info.plist"))
            precondition(Engine.hasCurrentDriver(at: driver.path) == (["11", "12"].contains(version)))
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
        print("Config tests passed")
    }
}
