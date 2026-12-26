import SwiftUI
import ServiceManagement

@main
struct KoeApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate

    var body: some Scene {
        MenuBarExtra("Koe", systemImage: "waveform") {
            Panel(engine: delegate.engine)
        }
        .menuBarExtraStyle(.window)
    }
}

// The menu content is transient. Keep audio and CLI synchronization alive
// from launch through quit, including when the menu has never been opened.
@MainActor
final class AppDelegate: NSObject, NSApplicationDelegate {
    let engine = Engine()
    private var monitor: Task<Void, Never>?

    func applicationDidFinishLaunching(_ notification: Notification) {
        engine.start()
        if engine.needsDriver {
            let alert = NSAlert()
            alert.messageText = "Install the Koe audio driver?"
            alert.informativeText = "Koe needs a virtual microphone. macOS will ask for administrator approval. Audio will stop briefly during installation."
            alert.addButton(withTitle: "Install…")
            alert.addButton(withTitle: "Not Now")
            NSApp.activate()
            if alert.runModal() == .alertFirstButtonReturn { engine.install() }
        }
        monitor = Task {
            while !Task.isCancelled {
                do { try await Task.sleep(for: .milliseconds(150)) } catch { break }
                engine.sync()
            }
        }
    }

    func applicationWillTerminate(_ notification: Notification) {
        monitor?.cancel()
        engine.stop()
    }
}

struct Panel: View {
    let engine: Engine
    @State private var saved = false
    @State private var login = SMAppService.mainApp.status

    private func setLogin(_ enabled: Bool) {
        do {
            if enabled { try SMAppService.mainApp.register() }
            else { try SMAppService.mainApp.unregister() }
        } catch {
            engine.issue = "Could not change login settings. Check System Settings → General → Login Items."
        }
        login = SMAppService.mainApp.status
    }

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                Text("Koe").font(.headline)
                HStack(spacing: 5) {
                    Circle().fill(engine.connected ? Color.green : Color.secondary).frame(width: 7, height: 7)
                    Text(engine.connected ? "Live" : "Offline").foregroundStyle(.secondary)
                }.font(.callout)
                Spacer()
                Button("Reload", systemImage: "arrow.clockwise", action: engine.reload)
                    .keyboardShortcut("r").help("Reload config.toml")
                Button("Save", systemImage: saved ? "checkmark" : "square.and.arrow.down") {
                    engine.issue = nil
                    engine.save()
                    saved = engine.issue == nil
                }
                .keyboardShortcut("s").help("Save to \(engine.file?.path ?? "config.toml")")
                .task(id: saved) {
                    if saved { try? await Task.sleep(for: .seconds(1)); saved = false }
                }
            }
            .labelStyle(.iconOnly).buttonStyle(.borderless)
            .padding(.horizontal, 18).frame(height: 44)
            Divider()
            if engine.needsDriver {
                Button("Install Audio Driver…", action: engine.install).padding(.top, 12)
            } else if engine.needsMicrophone {
                Button("Allow Microphone in System Settings…") {
                    NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_Microphone")!)
                }.padding(.top, 12)
            }
            if let issue = engine.issue {
                HStack {
                    Text(issue).font(.callout).fixedSize(horizontal: false, vertical: true)
                    Spacer()
                    Button("Dismiss", systemImage: "xmark") { engine.issue = nil }.labelStyle(.iconOnly)
                }.padding(.horizontal, 18).padding(.top, 12)
            }
            HStack(spacing: 24) {
                Dial(title: "Pitch", value: engine.pitch, tint: Color(red: 0.20, green: 0.53, blue: 0.99)) { engine.set(0, $0) }
                Dial(title: "Formant", value: engine.formant, tint: Color(red: 0.57, green: 0.39, blue: 0.95)) { engine.set(1, $0) }
            }.padding(.vertical, 18)
            Divider()
            HStack {
                Toggle("Launch at Login", isOn: Binding(
                    get: { login == .enabled || login == .requiresApproval },
                    set: setLogin
                )).toggleStyle(.switch).controlSize(.small)
                Spacer()
                Button("Quit Koe") { NSApp.terminate(nil) }.keyboardShortcut("q").buttonStyle(.borderless)
            }.padding(.horizontal, 18).frame(height: 46)
            if login == .requiresApproval {
                Button("Approve in Login Items…") { SMAppService.openSystemSettingsLoginItems() }.padding(.bottom, 12)
            }
        }
        .frame(width: 356)
        .onAppear { login = SMAppService.mainApp.status; engine.sync() }
    }
}

struct Dial: View {
    let title: String
    let value: Float
    let tint: Color
    let change: (Float) -> Void
    @State private var origin: Float?
    private var angle: Double { Double(value) * 11.25 }
    private var label: String { value == 0 ? "0.0" : String(format: "%+.1f", value) }

    private func adjust(_ next: Float) {
        change(min(12, max(-12, (next * 10).rounded() / 10)))
    }

    var body: some View {
        VStack(spacing: 10) {
            Text(title).font(.headline)
            ZStack {
                ForEach(-12...12, id: \.self) { i in
                    Capsule().fill(.secondary.opacity(i % 3 == 0 ? 0.75 : 0.35))
                        .frame(width: 1.5, height: i % 3 == 0 ? 7 : 4)
                        .offset(y: -67).rotationEffect(.degrees(Double(i) * 11.25))
                }
                Circle().trim(from: 0.125, to: 0.875)
                    .stroke(.secondary.opacity(0.16), style: StrokeStyle(lineWidth: 4, lineCap: .round))
                    .rotationEffect(.degrees(90)).frame(width: 114, height: 114)
                Circle().trim(from: min(0.5, 0.5 + angle / 360), to: max(0.5, 0.5 + angle / 360))
                    .stroke(tint, style: StrokeStyle(lineWidth: 4, lineCap: .round))
                    .rotationEffect(.degrees(90)).frame(width: 114, height: 114)
                Circle().fill(Color(nsColor: .controlBackgroundColor).gradient)
                    .overlay(Circle().strokeBorder(.primary.opacity(0.09)))
                    .frame(width: 98,height: 98).shadow(color: .black.opacity(0.16), radius: 4,y: 3)
                Capsule().fill(tint).frame(width: 4,height: 16).offset(y: -34).rotationEffect(.degrees(angle))
            }
            .frame(width: 144, height: 144)
            .contentShape(Circle())
            .gesture(DragGesture(minimumDistance: 1).onChanged { event in
                if origin == nil { origin = value }
                adjust((origin ?? value) - Float(event.translation.height) / 8)
            }.onEnded { _ in origin = nil })
            .onTapGesture(count: 2) { change(0) }
            .help("Drag up or down · Double-click to reset")
            .padding(.bottom, -18)
            HStack(alignment: .firstTextBaseline, spacing: 4) {
                Text(label).font(.system(size: 20, weight: .medium, design: .rounded)).monospacedDigit()
                Text("st").foregroundStyle(.secondary)
            }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(title).accessibilityValue("\(label) semitones")
        .accessibilityAdjustableAction { adjust(value + ($0 == .increment ? 0.1 : -0.1)) }
    }
}
