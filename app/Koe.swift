import SwiftUI
import KoeUI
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
        let controller = NSHostingController(rootView: StandalonePanel(engine: engine))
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

    private func offerDriver() {
        let alert = NSAlert()
        alert.messageText = "Koe のオーディオドライバーをインストールまたは更新しますか？"
        alert.informativeText = "Koe の仮想デバイスで音声を処理するために必要です。macOS が管理者の承認を求めます。作業中は一時的に音が途切れます。"
        alert.addButton(withTitle: "インストール…")
        alert.addButton(withTitle: "今はしない")
        NSApp.activate()
        if alert.runModal() == .alertFirstButtonReturn { engine.install() }
    }

    private func startMonitoring(prompt: Bool) {
        engine.start()
        if prompt && engine.needsDriver { offerDriver() }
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

private extension Engine {
    func install() {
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
            issue = "インストールが完了しませんでした。Koe を開き直して再試行してください。"
            return
        }
        driverInstalled()
    }
}

private struct StandalonePanel: View {
    let engine: Engine
    @State private var login: SMAppService.Status = .notRegistered

    private func setLogin(_ enabled: Bool) {
        do {
            if enabled { try SMAppService.mainApp.register() }
            else { try SMAppService.mainApp.unregister() }
        } catch {
            engine.issue = "ログイン設定を変更できませんでした。「システム設定」の「一般」でログイン項目を確認してください。"
        }
        login = SMAppService.mainApp.status
    }

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                Text("Koe").font(.headline)
                HStack(spacing: 5) {
                    Circle().fill(engine.live ? Color.green : Color.secondary).frame(width: 7, height: 7)
                    Text(engine.status).foregroundStyle(.secondary)
                }.font(.callout)
                .help(["Koe", engine.scene, engine.stopReason].compactMap { $0 }.joined(separator: " · "))
                Spacer()
                PanelActions(engine: engine)
            }
            .padding(.horizontal, 18).frame(height: 44)
            Divider()
            if engine.needsDriver {
                Button("オーディオドライバーをインストールまたは更新…", action: engine.install).padding(.top, 12)
            }
            PanelDials(engine: engine).padding(.vertical, 12)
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
        .onAppear {
            login = SMAppService.mainApp.status
            engine.sync()
        }
    }
}
