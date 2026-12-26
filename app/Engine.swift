import AppKit
import AVFoundation
import Observation
import Darwin

// The CLI owns the audio session and the exclusive lock. The GUI only maps
// the two atomic settings after the CLI has released its startup lock.
@MainActor @Observable
final class Engine {
    private(set) var pitch: Float = 0
    private(set) var formant: Float = 0
    var issue: String?
    var needsDriver = false
    var needsMicrophone = false
    private var requesting = false
    var connected = false
    private var process: Process?
    private var mapping: UnsafeMutableRawPointer?
    private var fd: Int32 = -1
    private var pending = Set<Int>()
    static let driver = "/Library/Audio/Plug-Ins/HAL/Koe.driver"

    init() {
        // Show saved values even when the driver or microphone is unavailable.
        // Attaching to a running CLI takes precedence without writing to it.
        var settings = KoeValues()
        if koe_config_read(&settings) == 0 {
            pitch = settings.pitch
            formant = settings.formant
        }
    }

    var file: URL? {
        var path = [CChar](repeating: 0, count: Int(PATH_MAX))
        guard koe_config_path(&path, path.count) == 0 else { return nil }
        return URL(fileURLWithFileSystemRepresentation: path, isDirectory: false, relativeTo: nil)
    }

    func reload() {
        var settings = KoeValues()
        guard koe_config_read(&settings) == 0 else {
            issue = "Cannot read config.toml. Use pitch and formant numbers from −12 to +12."
            return
        }
        set(0, settings.pitch)
        set(1, settings.formant)
    }

    func save() {
        guard let file else { issue = "Cannot locate the settings folder."; return }
        do {
            try FileManager.default.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
            try "pitch = \(pitch)\nformant = \(formant)\n".write(to: file, atomically: true, encoding: .utf8)
        } catch { issue = "Could not save settings to \(file.path)." }
    }

    func set(_ index: Int, _ value: Float) {
        if index == 0 { pitch = value } else { formant = value }
        if let mapping {
            koe_store(UInt64(UInt(bitPattern: mapping)) + UInt64(index * 8), UInt64(value.bitPattern))
        } else { pending.insert(index) }
    }

    func start() {
        guard process == nil, !connected else { return }
        needsDriver = !FileManager.default.fileExists(atPath: Self.driver + "/Contents/MacOS/Koe")
        guard !needsDriver, !requesting else { return }
        if AVCaptureDevice.authorizationStatus(for: .audio) == .notDetermined {
            requesting = true
            AVCaptureDevice.requestAccess(for: .audio) { granted in
                Task { @MainActor in
                    self.requesting = false
                    self.needsMicrophone = !granted
                    if granted { self.start() }
                }
            }
            return
        }
        needsMicrophone = AVCaptureDevice.authorizationStatus(for: .audio) != .authorized
        if attach() || needsMicrophone { return }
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
        guard fstat(state, &info) == 0, info.st_size == 16,
              flock(state, LOCK_SH | LOCK_NB) == -1, errno == EWOULDBLOCK,
              let ptr = mmap(nil, 16, PROT_READ | PROT_WRITE, MAP_SHARED, state, 0), ptr != MAP_FAILED else {
            close(state)
            return false
        }
        fd = state
        mapping = ptr
        connected = true
        if pending.contains(0) { set(0, pitch) }
        if pending.contains(1) { set(1, formant) }
        pending.removeAll()
        sync()
        return true
    }

    func sync() {
        if needsMicrophone && AVCaptureDevice.authorizationStatus(for: .audio) == .authorized {
            needsMicrophone = false
            start()
        }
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
        let p = Float(bitPattern: UInt32(truncatingIfNeeded: koe_load(base)))
        let f = Float(bitPattern: UInt32(truncatingIfNeeded: koe_load(base + 8)))
        if pitch != p { pitch = p }
        if formant != f { formant = f }
    }

    private func disconnect() {
        if let mapping { munmap(mapping, 16); close(fd) }
        mapping = nil
        connected = false
    }

    func stop() {
        disconnect()
        if let task = process, task.isRunning { task.interrupt() }
        process = nil
    }

    func install() {
        let source = Bundle.main.resourceURL!.appending(path: "Koe.driver").path
        let quoted = source.replacingOccurrences(of: "\\", with: "\\\\").replacingOccurrences(of: "\"", with: "\\\"")
        // Stage under the system-owned HAL directory. Verify the copied bundle
        // before making it visible to Core Audio. macOS handles authorization.
        let script = """
        set src to quoted form of "\(quoted)"
        do shell script ("set -eu; cd /Library/Audio/Plug-Ins/HAL; test ! -e Koe.driver; tmp=$(/usr/bin/mktemp -d .koe.XXXXXX); trap '/bin/rm -rf $tmp' EXIT; /usr/bin/ditto " & src & " $tmp/Koe.driver; /usr/sbin/chown -Rh root:wheel $tmp/Koe.driver; /bin/chmod -R go-w $tmp/Koe.driver; /usr/bin/codesign --verify --strict -R='anchor apple generic and identifier \\\"dev.amas.koe.driver\\\" and certificate leaf[subject.OU] = \\\"P5X9736J6B\\\"' $tmp/Koe.driver; /bin/mv $tmp/Koe.driver .; /usr/bin/killall coreaudiod") with administrator privileges
        """
        var error: NSDictionary?
        guard NSAppleScript(source: script)?.executeAndReturnError(&error) != nil, error == nil else {
            issue = "Installation cancelled or unsuccessful. Reopen Koe to try again."
            return
        }
        needsDriver = false
        Task { try? await Task.sleep(for: .seconds(2)); start() }
    }
}

private extension String {
    var nonEmpty: String? { isEmpty ? nil : self }
}
