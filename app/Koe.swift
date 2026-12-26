import SwiftUI

@main
struct KoeApp: App {
    @State private var engine = Engine()
    var body: some Scene {
        Window("Koe", id: "koe") {
            Panel(engine: engine)
                .onReceive(NotificationCenter.default.publisher(for: NSApplication.willTerminateNotification)) { _ in engine.stop() }
        }
        .windowResizability(.contentSize)
        .commands { CommandGroup(replacing: .newItem) {} }
    }
}

struct Panel: View {
    @Bindable var engine: Engine
    @State private var saved = false

    var body: some View {
        HStack(spacing: 38) {
            Dial(title: "Pitch", value: engine.pitch, tint: Color(red: 0.20, green: 0.53, blue: 0.99)) { engine.set(0, $0) }
            Dial(title: "Formant", value: engine.formant, tint: Color(red: 0.57, green: 0.39, blue: 0.95)) { engine.set(1, $0) }
        }
        .padding(.horizontal, 36).padding(.vertical, 26)
        .toolbar {
            ToolbarItem(placement: .principal) {
                HStack(spacing: 6) {
                    Circle().fill(engine.connected ? Color.green : Color.secondary).frame(width: 7, height: 7)
                    Text(engine.connected ? "Live" : "Offline").font(.callout).foregroundStyle(.secondary)
                }
            }
            ToolbarItemGroup {
                Button("Reload", systemImage: "arrow.clockwise", action: engine.reload)
                    .keyboardShortcut("r").help("Reload config.toml")
                Button("Save", systemImage: saved ? "checkmark" : "square.and.arrow.down") {
                    engine.save()
                    if engine.issue == nil { saved = true }
                }
                .keyboardShortcut("s").help("Save to \(engine.file?.path ?? "config.toml")")
                .task(id: saved) {
                    if saved { try? await Task.sleep(for: .seconds(1)); saved = false }
                }
            }
        }
        .task {
            engine.start()
            while !Task.isCancelled {
                try? await Task.sleep(for: .milliseconds(100))
                if !Task.isCancelled { engine.sync() }
            }
        }
        .onDisappear { engine.stop() }
        .alert("Install the Koe audio driver?", isPresented: $engine.installing) {
            Button("Install…", action: engine.install)
            Button("Not Now", role: .cancel) {}
        } message: {
            Text("Koe needs a virtual microphone. macOS will ask for administrator approval. Audio will stop briefly during installation.")
        }
        .alert("Koe", isPresented: Binding(get: { engine.issue != nil }, set: { if !$0 { engine.issue = nil } })) {
            Button("OK") { engine.issue = nil }
        } message: { Text(engine.issue ?? "") }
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
        VStack(spacing: 12) {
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
            HStack(alignment: .firstTextBaseline, spacing: 4) {
                Text(label).font(.system(size: 23, weight: .medium, design: .rounded)).monospacedDigit()
                Text("st").foregroundStyle(.secondary)
            }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(title).accessibilityValue("\(label) semitones")
        .accessibilityAdjustableAction { adjust(value + ($0 == .increment ? 0.1 : -0.1)) }
    }
}
