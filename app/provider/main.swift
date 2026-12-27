import Foundation
import CryptoKit

// A single request per process. Do not attach to the CLI, HAL, or AppKit.
struct Request: Decodable {
    struct Args: Decodable {
        let uid: String
        let expected_revision: String?
        let params: [String: Float]?
    }
    let version: Int
    let op: String
    let args: Args
}

struct Failure: Error { let message: String; init(_ message: String) { self.message = message } }

func run() throws -> [String: Any] {
    let bytes = FileHandle.standardInput.readDataToEndOfFile()
    guard bytes.count <= 65536 else { throw Failure("要求が大きすぎます。") }
    let r = try JSONDecoder().decode(Request.self, from: bytes)
    var path = [CChar](repeating: 0, count: Int(PATH_MAX))
    guard r.version == 1, r.args.uid == "Koe_UID", ["load", "save"].contains(r.op),
          koe_config_path(&path, path.count) == 0 else { throw Failure("Koe の設定要求が不正です。") }
    let url = URL(fileURLWithFileSystemRepresentation: path, isDirectory: false, relativeTo: nil)
    let dir = url.deletingLastPathComponent()
    if r.op == "save" {
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    }
    let fd = open(dir.path, O_RDONLY | O_DIRECTORY | O_CLOEXEC)
    defer { if fd >= 0 { close(fd) } }
    if r.op == "save" && (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) != 0) {
        throw Failure("Koe の設定をロックできません。")
    }
    func revision() throws -> String {
        var st = stat()
        if lstat(url.path, &st) != 0 {
            if errno == ENOENT { return "default" }
            throw Failure("Koe の設定ファイルを確認できません。")
        }
        guard st.st_mode & S_IFMT == S_IFREG, st.st_size <= 1048576 else {
            throw Failure("Koe の設定ファイルが不正です。")
        }
        return SHA256.hash(data: try Data(contentsOf: url)).map { String(format: "%02x", $0) }.joined()
    }
    let original = try revision()
    var values = KoeValues()
    guard koe_config_read(&values) == 0, try revision() == original else {
        throw Failure("Koe の設定を読み込めません。config.toml を確認してください。")
    }
    if r.op == "save" {
        guard let params = r.args.params, params.count == 2,
              let p = params["pitch"], let f = params["formant"],
              abs(p) <= 12, abs(f) <= 12 else { throw Failure("声質の値が範囲外です。") }
        guard r.args.expected_revision == original, try revision() == original else {
            throw Failure("Koe の設定が変更されました。再読込してください。")
        }
        values = KoeValues(pitch: p, formant: f)
        try "pitch = \(p)\nformant = \(f)\n".write(to: url, atomically: true, encoding: .utf8)
    }
    let rev = r.op == "save" ? try revision() : original
    return ["uid": r.args.uid, "revision": rev, "origin": rev == "default" ? "default" : "config",
            "params": ["pitch": values.pitch, "formant": values.formant]]
}

func reply(_ object: [String: Any]) {
    if let data = try? JSONSerialization.data(withJSONObject: object) {
        print(String(decoding: data, as: UTF8.self))
    }
}

do { reply(["ok": true, "data": try run()]) }
catch { reply(["ok": false, "error": ["message": (error as? Failure)?.message ?? "Koe の設定を処理できません。"]]) }
