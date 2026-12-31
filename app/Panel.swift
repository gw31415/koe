import SwiftUI

extension Engine {
    package var status: String {
        if remoteStandalone { return connected ? "単体用" : "接続中" }
        if routerID == nil { return live ? "処理中" : "待機中" }
        guard connected else { return "接続中" }
        return live ? "処理中" : "配線停止中"
    }

    package var stopReason: String? {
        guard let reason else { return nil }
        return switch reason {
        case "paused": "AudioRouter が一時停止しています。"
        case "muted": "AudioRouter がミュートされています。"
        case "panic": "緊急停止中です。"
        case "not_sending", "Route inactive": "有効な配線がありません。"
        case "Controller unavailable": "処理を利用できません。"
        default: reason
        }
    }
}

package struct PanelActions: View {
    let engine: Engine
    @State private var saved = false

    package init(engine: Engine) { self.engine = engine }

    private let saveLabel = "Koe 単体の設定を保存"
    private var reloadLabel: String {
        engine.routerID == nil ? "Koe 単体の設定を再読込" : "声質の一時変更を取り消す"
    }

    package var body: some View {
        HStack(spacing: 10) {
            Button(reloadLabel, systemImage: engine.routerID == nil ? "arrow.clockwise" : "arrow.uturn.backward", action: engine.reload)
                .disabled(!engine.canReload)
                .keyboardShortcut(engine.remote ? nil : KeyboardShortcut("r"))
                .help(reloadLabel)
            if engine.canSave {
                Button(saveLabel, systemImage: saved ? "checkmark" : "square.and.arrow.down") {
                    engine.issue = nil
                    engine.save()
                }
                .disabled(!engine.canReload)
                .onChange(of: engine.successfulSaves) {
                    saved = true
                }
                .keyboardShortcut(engine.remote ? nil : KeyboardShortcut("s"))
                .help(saveLabel)
                .task(id: engine.successfulSaves) {
                    if saved { try? await Task.sleep(for: .seconds(1)); saved = false }
                }
            }
        }
        .labelStyle(.iconOnly).buttonStyle(.borderless)
    }
}

package struct PanelDials: View {
    let engine: Engine

    package init(engine: Engine) { self.engine = engine }

    package var body: some View {
        let spacing: CGFloat = engine.remote ? 0 : 24
        let dialWidth: CGFloat? = engine.remote ? .infinity : nil
        HStack(spacing: spacing) {
            Dial(title: "Pitch", value: engine.pitch, tint: Color(red: 0.20, green: 0.53, blue: 0.99)) { engine.set(0, $0) }
                .frame(maxWidth: dialWidth)
            Dial(title: "Formant", value: engine.formant, tint: Color(red: 0.57, green: 0.39, blue: 0.95)) { engine.set(1, $0) }
                .frame(maxWidth: dialWidth)
        }.id(engine.generation).disabled(!engine.canReload).opacity(engine.canReload ? 1 : 0.55)
    }
}

struct Panel: View {
    let engine: Engine

    var body: some View {
        PanelDials(engine: engine)
            .frame(maxWidth: .infinity)
            .overlay(alignment: .topTrailing) { PanelActions(engine: engine).padding(.trailing, 3) }
            .overlay(alignment: .topLeading) {
                if !engine.live || engine.remoteStandalone {
                    Text(engine.status)
                        .font(.caption).foregroundStyle(.secondary)
                        .help(engine.stopReason ?? engine.status)
                }
            }
            .padding(.vertical, 6)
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
            }.onEnded { event in
                if let start = origin { adjust(start - Float(event.translation.height) / 8) }
                origin = nil
            })
            .onTapGesture(count: 2) { change(0) }
            .help("上下にドラッグで調整・ダブルクリックでリセット")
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
