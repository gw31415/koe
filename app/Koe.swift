import SwiftUI
#if !KOE_EMBEDDED
import ServiceManagement

@main
@MainActor
enum KoeApp {
    static func main() {
        let app = NSApplication.shared
        let delegate = AppDelegate()
        app.setActivationPolicy(.accessory)
        app.delegate = delegate
        withExtendedLifetime(delegate) { app.run() }
    }
}

@MainActor
final class AppDelegate: NSObject, NSApplicationDelegate {
    // No status item or hosting hierarchy exists until standalone ownership
    // is confirmed. The icon is installed once, independent of engine updates.
    private var item: NSStatusItem?
    private var popover: NSPopover?

    private func addMenu() {
        let status = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        item = status
        guard let button = status.button else { return }
        button.image = NSImage(systemSymbolName: "waveform", accessibilityDescription: "Koe")
        button.toolTip = "Koe"
        button.target = self
        button.action = #selector(togglePanel)
    }

    @objc private func togglePanel() {
        guard let button = item?.button else { return }
        if let popover, popover.isShown {
            popover.performClose(nil)
            return
        }
        let panel = NSPopover()
        panel.behavior = .transient
        let controller = NSHostingController(rootView: Panel(engine: engine))
        controller.sizingOptions = [.preferredContentSize]
        panel.contentViewController = controller
        panel.contentSize = controller.view.fittingSize
        popover = panel
        NSApp.activate()
        panel.show(relativeTo: button.bounds, of: button, preferredEdge: .minY)
        panel.contentViewController?.view.window?.makeKey()
        showIssue()
    }

    private func showIssue() {
        guard let message = engine.issue, let parent = popover?.contentViewController?.view.window,
              parent.attachedSheet == nil else { return }
        let alert = NSAlert()
        alert.messageText = "Koe"
        alert.informativeText = message
        alert.beginSheetModal(for: parent) { [weak self] _ in
            guard let self else { return }
            if self.engine.issue == message { self.engine.issue = nil }
            self.showIssue()
        }
    }

    private func removeMenu() {
        popover?.close()
        popover = nil
        if let item { NSStatusBar.system.removeStatusItem(item) }
        item = nil
    }

    private var ownership: Task<Void, Never>?
    let engine = Engine()
    private var monitor: Task<Void, Never>?

    func applicationDidFinishLaunching(_ notification: Notification) {
        engine.reportIssue = { [weak self] _ in self?.showIssue() }
        let event = NSAppleEventManager.shared().currentAppleEvent
        let login = event?.paramDescriptor(forKeyword: AEKeyword(keyAEPropData))?.enumCodeValue == keyAELaunchedAsLogInItem
            || event?.paramDescriptor(forKeyword: AEKeyword(keyAELaunchedAsLogInItem)) != nil
        ownership = Task {
            var launch = Handoff.Launch(login: login)
            var released = false
            var remoteOpened = false
            var idleEpoch: String?
            var failedProbes = 0
            while !Task.isCancelled {
                let owner = await Task.detached { Router.owner() }.value
                guard !Task.isCancelled else { return }
                switch launch.observe(owner) {
                case .managed:
                    failedProbes = 0
                    if launch.takePresentation() {
                        remoteOpened = await Task.detached { Router.openPanel() }.value
                        if !remoteOpened {
                            let alert = NSAlert()
                            alert.messageText = "AudioRouter で Koe の設定を開けませんでした。"
                            alert.runModal()
                        }
                    }
                    guard !Task.isCancelled else { return }
                    let values = engine.ownsRunner && engine.connected ? engine.currentValues : nil
                    let response = await Task.detached { Handoff.probe(values: values) }.value
                    guard !Task.isCancelled else { return }
                    if let result = response {
                        let state = result.state
                        if state.owned || (!engine.ownsRunner && !released && state.mode == "busy") {
                            // A separate CLI never belongs to this process.
                            monitor?.cancel()
                            engine.stop()
                            removeMenu()
                            NSApp.terminate(nil)
                            return
                        }
                        if state.mode == "busy", state.delegated == true,
                           engine.ownsRunner, engine.connected, values != nil {
                            removeMenu()
                            engine.set(0, state.params["pitch"]!)
                            engine.set(1, state.params["formant"]!)
                            if result.idle && idleEpoch == state.owner_epoch {
                                monitor?.cancel()
                                monitor = nil
                                engine.stop()
                                released = true
                            }
                        }
                        idleEpoch = result.idle ? state.owner_epoch : nil
                    } else {
                        idleEpoch = nil
                        // A fresh manual/log-in launch owns no audio to transfer.
                        // Pending discovery is handled by the already running host.
                        if !engine.ownsRunner && !released && (login || remoteOpened) {
                            NSApp.terminate(nil)
                            return
                        }
                    }
                case .standalone:
                    idleEpoch = nil
                    failedProbes = 0
                    if item == nil {
                        addMenu()
                        if monitor == nil { startMonitoring(prompt: launch.takePresentation()) }
                        released = false
                    }
                case .discovering:
                    idleEpoch = nil
                case .unknown:
                    idleEpoch = nil
                    failedProbes += 1
                    if failedProbes >= 3 && !engine.ownsRunner && !released {
                        NSApp.terminate(nil)
                        return
                    }
                }
                do { try await Task.sleep(for: .milliseconds(400)) } catch { return }
            }
        }
    }

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        if item == nil { Task.detached { _ = Router.openPanel() } }
        return false
    }

    private func offerDriver(startAfterward: Bool) {
        let alert = NSAlert()
        alert.messageText = "Install or update the Koe audio driver?"
        alert.informativeText = "Koe processes audio routed to its virtual device. macOS will ask for administrator approval. Audio will stop briefly during installation."
        alert.addButton(withTitle: "Install…")
        alert.addButton(withTitle: "Not Now")
        NSApp.activate()
        if alert.runModal() == .alertFirstButtonReturn { engine.install(startAfterward: startAfterward) }
    }

    private func startMonitoring(prompt: Bool) {
        engine.start()
        if prompt && engine.needsDriver { offerDriver(startAfterward: true) }
        monitor = Task {
            while !Task.isCancelled {
                do { try await Task.sleep(for: .milliseconds(150)) } catch { break }
                engine.sync()
            }
        }
    }

    func applicationWillTerminate(_ notification: Notification) {
        removeMenu()
        ownership?.cancel()
        monitor?.cancel()
        engine.stop()
    }
}

#endif

struct Panel: View {
    let engine: Engine
    @State private var saved = false
    #if KOE_EMBEDDED
    private let spacing: CGFloat = 0
    private let dialWidth: CGFloat? = .infinity
    #else
    private let spacing: CGFloat = 24
    private let dialWidth: CGFloat? = nil
    @State private var login: SMAppService.Status = .notRegistered

    private func setLogin(_ enabled: Bool) {
        do {
            if enabled { try SMAppService.mainApp.register() }
            else { try SMAppService.mainApp.unregister() }
        } catch {
            engine.issue = "Could not change login settings. Check System Settings → General → Login Items."
        }
        login = SMAppService.mainApp.status
    }

    #endif

    private var status: String {
        if engine.remoteStandalone { return engine.connected ? "単体用" : "接続中" }
        if engine.routerID == nil { return engine.live ? "処理中" : "待機中" }
        guard engine.connected else { return "接続中" }
        return engine.live ? "処理中" : "配線停止中"
    }

    private func stopReason(_ code: String) -> String {
        switch code {
        case "paused": "AudioRouter が一時停止しています。"
        case "muted": "AudioRouter がミュートされています。"
        case "panic": "緊急停止中です。"
        case "not_sending", "Route inactive": "有効な配線がありません。"
        case "Controller unavailable": "処理を利用できません。"
        default: code
        }
    }

    private let saveLabel = "Koe 単体の設定を保存"
    private var reloadLabel: String {
        engine.routerID == nil ? "Koe 単体の設定を再読込" : "声質の一時変更を取り消す"
    }

    private var actions: some View {
        HStack(spacing: 10) {
            Button(reloadLabel, systemImage: engine.routerID == nil ? "arrow.clockwise" : "arrow.uturn.backward", action: engine.reload)
                .disabled(!engine.canReload)
                #if !KOE_EMBEDDED
                .keyboardShortcut("r")
                #endif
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
                #if !KOE_EMBEDDED
                .keyboardShortcut("s")
                #endif
                .help(saveLabel)
                .task(id: engine.successfulSaves) {
                    if saved { try? await Task.sleep(for: .seconds(1)); saved = false }
                }
            }
        }
        .labelStyle(.iconOnly).buttonStyle(.borderless)
    }

    private var dials: some View {
        HStack(spacing: spacing) {
            Dial(title: "Pitch", value: engine.pitch, tint: Color(red: 0.20, green: 0.53, blue: 0.99)) { engine.set(0, $0) }
                .frame(maxWidth: dialWidth)
            Dial(title: "Formant", value: engine.formant, tint: Color(red: 0.57, green: 0.39, blue: 0.95)) { engine.set(1, $0) }
                .frame(maxWidth: dialWidth)
        }.id(engine.generation).disabled(!engine.canReload).opacity(engine.canReload ? 1 : 0.55)
    }

    var body: some View {
        content
            .onAppear {
                engine.panelVisible = true
                #if !KOE_EMBEDDED
                login = SMAppService.mainApp.status
                engine.sync()
                #endif
            }
            .onDisappear { engine.panelVisible = false }
    }

    private var content: some View {
        #if KOE_EMBEDDED
        dials
            .frame(maxWidth: .infinity)
            .overlay(alignment: .topTrailing) { actions.padding(.trailing, 3) }
            .overlay(alignment: .topLeading) {
                if !engine.live || engine.remoteStandalone {
                    Text(status)
                        .font(.caption).foregroundStyle(.secondary)
                        .help(engine.reason.map(stopReason) ?? status)
                }
            }
            .padding(.vertical, 6)
        #else
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                Text("Koe").font(.headline)
                HStack(spacing: 5) {
                    Circle().fill(engine.live ? Color.green : Color.secondary).frame(width: 7, height: 7)
                    Text(status).foregroundStyle(.secondary)
                }.font(.callout)
                .help(["Koe", engine.scene, engine.reason.map(stopReason)].compactMap { $0 }.joined(separator: " · "))
                Spacer()
                actions
            }
            .padding(.horizontal, 18).frame(height: 44)
            Divider()
            if engine.needsDriver {
                Button("Install or Update Audio Driver…", action: engine.install).padding(.top, 12)
            }
            dials.padding(.vertical, 12)
            Divider()
            HStack {
                Toggle("ログイン時に起動", isOn: Binding(
                    get: { login == .enabled || login == .requiresApproval },
                    set: setLogin
                )).toggleStyle(.switch).controlSize(.small)
                Spacer()
                Button("Koe を終了") { NSApp.terminate(nil) }.keyboardShortcut("q").buttonStyle(.borderless)
            }.padding(.horizontal, 18).frame(height: 46)
            if login == .requiresApproval {
                Button("ログイン項目で許可…") { SMAppService.openSystemSettingsLoginItems() }.padding(.bottom, 12)
            }
        }
        .frame(width: 356)
        #endif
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
