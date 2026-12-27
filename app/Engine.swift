import AppKit
import Observation
import Darwin

// The CLI updates the HAL property and holds the exclusive lock. The GUI only maps
// the settings and connection status after the CLI has released its startup lock.
@MainActor @Observable
final class Engine {
    private(set) var pitch: Float = 0
    private(set) var formant: Float = 0
    @ObservationIgnored var reportIssue: ((String) -> Void)?
    var issue: String? {
        didSet {
            if let issue, issue != oldValue { reportIssue?(issue) }
        }
    }
    var needsDriver = false
    var connected = false
    private(set) var routerActive = false
    private(set) var reason: String?
    var live: Bool { connected && (routerID == nil || routerActive) }
    private let requestRouter: @Sendable (Router.Request) throws -> Router.Response
    private var process: Process?
    var ownsRunner: Bool { process?.isRunning == true }
    var currentValues: [String: Float] { ["pitch": pitch, "formant": formant] }
    private(set) var remoteStandalone = false
    private var ownerEpoch: String?
    private var fileRevision: String?
    var remote: Bool { remoteStandalone || routerID != nil }
    private var mapping: UnsafeMutableRawPointer?
    private var fd: Int32 = -1
    private var pending = Set<Int>()
    static let driver = "/Library/Audio/Plug-Ins/HAL/Koe.driver"

    private(set) var routerID: String?
    private(set) var scene: String?
    private(set) var successfulSaves = 0
    var canSave: Bool { routerID == nil }
    var canReload: Bool { !remote || connected }
    private(set) var generation: UInt64?
    private var revision: UInt64?
    var panelVisible = false
    private var sending = false
    private var changes: [String: Float] = [:]
    private var action: String?
    private var transportEpoch = 0

    init() {
        requestRouter = { try Router.send($0) }
        // The current processor catalog supersedes any persisted controller
        // choice. Only a native embedded panel initializes routerID.
        // Show saved values even when the driver is unavailable.
        // Attaching to a running CLI takes precedence without writing to it.
        var settings = KoeValues()
        if koe_config_read(&settings) == 0 {
            pitch = settings.pitch
            formant = settings.formant
        }
    }

    init(processor: String?, transport: @escaping @Sendable (Router.Request) throws -> Router.Response) {
        routerID = processor
        requestRouter = transport
    }

    var file: URL? {
        var path = [CChar](repeating: 0, count: Int(PATH_MAX))
        guard koe_config_path(&path, path.count) == 0 else { return nil }
        return URL(fileURLWithFileSystemRepresentation: path, isDirectory: false, relativeTo: nil)
    }

    // Unbound devices still have a live control owner. Never attach to a
    // local CLI or open a file from AudioRouter's process.
    init(remoteStandalone: Void) {
        self.remoteStandalone = true
        requestRouter = { try Router.send($0) }
    }

    private func exchangeStandalone() {
        guard !sending else { return }
        let op = changes.isEmpty ? action ?? "status" : "set"
        let expected = ownerEpoch
        let version = op == "save" || op == "reset" ? fileRevision : nil
        let values = changes
        changes.removeAll()
        if op != "set" { action = nil }
        sending = true
        let epoch = transportEpoch
        Task {
            let reply = await Task.detached {
                try? Router.control(op, epoch: op == "status" ? nil : expected, revision: version, values: values)
            }.value
            guard epoch == transportEpoch else { return }
            sending = false
            guard reply?.ok == true, let state = reply?.data, state.standalone,
                  op == "status" || state.owner_epoch == expected else {
                changes.removeAll()
                action = nil
                connected = false
                ownerEpoch = nil
                fileRevision = nil
                if let problem = reply?.error { issue = problem.message }
                else if let message = reply?.data?.error { issue = message }
                else if reply == nil { issue = "AudioRouter に接続できません。再試行しています。" }
                return
            }
            issue = nil
            if state.owner_epoch != expected || (op == "status" && state.revision != fileRevision) {
                changes.removeAll()
                action = nil
            }
            ownerEpoch = state.owner_epoch
            fileRevision = state.revision
            if changes["pitch"] == nil { pitch = state.params["pitch"]! }
            if changes["formant"] == nil { formant = state.params["formant"]! }
            connected = true
            if op == "save" { successfulSaves += 1 }
            if !changes.isEmpty || action != nil { exchangeStandalone() }
        }
    }

    private func exchange() {
        if remoteStandalone { exchangeStandalone(); return }
        guard let id = routerID, !sending else { return }
        let op = changes.isEmpty ? action ?? "get" : "set"
        let request = Router.Request(op: "processor." + op, args: .init(
            id: id, selection_generation: op == "get" ? nil : generation,
            set: op == "set" ? changes : nil), if_revision: op == "get" ? nil : revision)
        changes.removeAll()
        if op != "set" { action = nil }
        sending = true
        let epoch = transportEpoch
        let send = requestRouter
        Task {
            let response = await Task.detached { try? send(request) }.value
            guard epoch == transportEpoch else { return }
            sending = false
            guard let response, response.ok, let data = response.data, data.id == id,
                  let p = data.params["pitch"], let f = data.params["formant"] else {
                if op != "get", let code = response?.error?.code, ["conflict", "stale_form"].contains(code) {
                    changes.removeAll()
                    action = nil
                    issue = "設定が変更されました。最新の値を確認してからやり直してください。"
                    exchange()
                    return
                }
                // A rejected reset does not mean the control socket went
                // away. Keep the current selection and any subsequent dial edits.
                if op == "reset", let error = response?.error {
                    issue = error.message
                    if !changes.isEmpty || action != nil { exchange() }
                    return
                }
                connected = false
                routerActive = false
                reason = nil
                revision = nil
                generation = nil
                changes.removeAll()
                action = nil
                issue = response?.error?.message ?? "AudioRouter に接続できません。再試行しています。"
                return
            }
            issue = nil
            // A polling response must not silently rebase edits queued while
            // the user was still looking at the previous revision.
            if generation != data.selection_generation || (op == "get" && revision != response.revision) {
                if !changes.isEmpty || action != nil {
                    issue = "設定が変更されました。最新の値を確認してからやり直してください。"
                }
                changes.removeAll()
                action = nil
            }
            if changes["pitch"] == nil { pitch = p }
            if changes["formant"] == nil { formant = f }
            revision = response.revision
            generation = data.selection_generation
            scene = data.scene
            routerActive = data.healthy && data.active
            reason = routerActive ? nil : data.reason ?? (data.healthy ? "Route inactive" : "Controller unavailable")
            connected = true
            if !changes.isEmpty || action != nil { exchange() }
        }
    }

    func reload() {
        issue = nil
        if remote {
            if connected { changes.removeAll(); action = "reset"; exchange() }
            return
        }
        var settings = KoeValues()
        guard koe_config_read(&settings) == 0 else {
            issue = "config.toml を読み込めません。pitch と formant は −12〜+12 の数値で指定してください。"
            return
        }
        set(0, settings.pitch)
        set(1, settings.formant)
    }

    func save() {
        guard canSave else { return }
        if remoteStandalone {
            if connected { action = "save"; exchange() }
            return
        }
        guard let file else { issue = "設定フォルダが見つかりません。"; return }
        do {
            try FileManager.default.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
            try "pitch = \(pitch)\nformant = \(formant)\n".write(to: file, atomically: true, encoding: .utf8)
            successfulSaves += 1
        } catch { issue = "設定を保存できません。\(file.path)" }
    }

    func set(_ index: Int, _ value: Float) {
        if index == 0 { pitch = value } else { formant = value }
        if remote {
            guard connected else { return }
            changes[index == 0 ? "pitch" : "formant"] = value
            exchange()
        } else if let mapping {
            koe_store(UInt64(UInt(bitPattern: mapping)) + UInt64(index * 8), UInt64(value.bitPattern))
        } else { pending.insert(index) }
    }

    static func hasCurrentDriver(at path: String) -> Bool {
        let contents = URL(fileURLWithPath: path).appending(path: "Contents")
        guard FileManager.default.isExecutableFile(atPath: contents.appending(path: "MacOS/Koe").path),
              let data = try? Data(contentsOf: contents.appending(path: "Info.plist")),
              let info = try? PropertyListSerialization.propertyList(from: data, format: nil) as? [String: Any],
              let version = info["CFBundleVersion"] as? String else { return false }
        return (Int(version) ?? 0) >= 12
    }

    func start() {
        if remote { exchange(); return }
        guard process == nil, mapping == nil else { return }
        needsDriver = !Self.hasCurrentDriver(at: Self.driver)
        guard !needsDriver, !attach() else { return }
        let task = Process()
        task.executableURL = Bundle.main.bundleURL.appending(path: "Contents/Helpers/koe")
        let errors = Pipe()
        task.standardError = errors
        task.standardOutput = FileHandle.nullDevice
        task.terminationHandler = { [weak self] child in
            let data = errors.fileHandleForReading.readDataToEndOfFile()
            Task { @MainActor [weak self] in
                guard let self, self.process === child else { return }
                self.process = nil
                if child.terminationStatus != 0 {
                    self.disconnect()
                    self.issue = String(data: data, encoding: .utf8)?.trimmingCharacters(in: .whitespaces).nonEmpty ?? "Audio engine stopped."
                }
            }
        }
        do { try task.run(); process = task }
        catch { issue = "Could not start the audio engine." }
    }

    private func attach() -> Bool {
        var path = [CChar](repeating: 0, count: Int(PATH_MAX))
        let size = koe_temp_dir(&path, path.count)
        guard size > 0, size <= path.count else { return false }
        let dir = URL(fileURLWithFileSystemRepresentation: path, isDirectory: true, relativeTo: nil).appending(path: "koe")
        let setup = open(dir.appending(path: "setup").path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC)
        guard setup >= 0 else { return false }
        defer { close(setup) }
        guard flock(setup, LOCK_SH | LOCK_NB) == 0 else { return false }
        let state = open(dir.appending(path: "state").path, O_RDWR | O_NOFOLLOW | O_CLOEXEC)
        guard state >= 0 else { return false }
        var info = stat()
        guard fstat(state, &info) == 0, info.st_size == 24,
              flock(state, LOCK_SH | LOCK_NB) == -1, errno == EWOULDBLOCK,
              let ptr = mmap(nil, 24, PROT_READ | PROT_WRITE, MAP_SHARED, state, 0), ptr != MAP_FAILED else {
            close(state)
            return false
        }
        fd = state
        mapping = ptr
        if pending.contains(0) { set(0, pitch) }
        if pending.contains(1) { set(1, formant) }
        pending.removeAll()
        sync()
        return true
    }

    func sync() {
        if remote { exchange(); return }
        guard !needsDriver else { return }
        guard let mapping else {
            _ = attach()
            return
        }
        if flock(fd, LOCK_SH | LOCK_NB) == 0 {
            disconnect()
            if process == nil { start() }
            return
        }
        let base = UInt64(UInt(bitPattern: mapping))
        connected = koe_load(base + 16) != 0
        let p = Float(bitPattern: UInt32(truncatingIfNeeded: koe_load(base)))
        let f = Float(bitPattern: UInt32(truncatingIfNeeded: koe_load(base + 8)))
        if pitch != p { pitch = p }
        if formant != f { formant = f }
    }

    private func disconnect() {
        if let mapping { munmap(mapping, 24); close(fd) }
        mapping = nil
        connected = false
    }

    func stop() {
        transportEpoch += 1
        sending = false
        generation = nil
        revision = nil
        scene = nil
        routerActive = false
        reason = nil
        action = nil
        changes.removeAll()
        disconnect()
        if let task = process, task.isRunning { task.interrupt() }
        process = nil
    }

    func install() { install(startAfterward: true) }

    func install(startAfterward: Bool) {
        let source = Bundle.main.resourceURL!.appending(path: "Koe.driver").path
        let quoted = source.replacingOccurrences(of: "\\", with: "\\\\").replacingOccurrences(of: "\"", with: "\\\"")
        // Stage under the system-owned HAL directory. Verify the copied bundle
        // before making it visible to Core Audio. macOS handles authorization.
        let script = """
        set src to quoted form of "\(quoted)"
        do shell script ("set -eu; cd /Library/Audio/Plug-Ins/HAL; test ! -L Koe.driver; tmp=$(/usr/bin/mktemp -d .koe.XXXXXX); trap '/bin/rm -rf $tmp' EXIT; /usr/bin/ditto " & src & " $tmp/Koe.driver; /usr/sbin/chown -Rh root:wheel $tmp/Koe.driver; /bin/chmod -R go-w $tmp/Koe.driver; /usr/bin/codesign --verify --strict -R='anchor apple generic and identifier \\\"dev.amas.koe.driver\\\" and certificate leaf[subject.OU] = \\\"P5X9736J6B\\\"' $tmp/Koe.driver; if test -e Koe.driver; then /bin/mv Koe.driver $tmp/previous; fi; /bin/mv $tmp/Koe.driver . || { /bin/mv $tmp/previous Koe.driver; exit 1; }; /usr/bin/killall coreaudiod") with administrator privileges
        """
        var error: NSDictionary?
        guard NSAppleScript(source: script)?.executeAndReturnError(&error) != nil, error == nil else {
            issue = "Installation cancelled or unsuccessful. Reopen Koe to try again."
            return
        }
        issue = nil
        needsDriver = false
        guard startAfterward else { return }
        let epoch = transportEpoch
        Task {
            try? await Task.sleep(for: .seconds(2))
            if epoch == transportEpoch { start() }
        }
    }
}

private extension String {
    var nonEmpty: String? { isEmpty ? nil : self }
}
