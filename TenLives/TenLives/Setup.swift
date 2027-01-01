import AppKit
import SwiftUI

/// What the user chose on the way through the screens. It outlives the window, so a build goes on when the window is closed.
@MainActor
final class Setup: ObservableObject {
    static let shared = Setup()

    enum Screen: Equatable { case welcome, timeline, tools, choose, check(URL), diskType, disk, apps, build, ready }

    @Published var screen = Screen.welcome
    @Published private(set) var goingBack = false
    @Published var image: URL?
    @Published var kind: DiskKind?
    @Published var disk: ExternalDisk?

    /// What the user called it: the disk Mac OS X is installed on, or the installer. Empty: the usual name.
    @Published var names: [DiskKind: String] = [:]
    @Published var upscale = true

    let film = FilmCompare()
    let tools = ToolsInstaller()
    let apps = AppShelf()
    let build = ScriptRunner(stagesFile: "build/release-progress.json")

    /// room for apps on the chosen disk
    var roomForApps: Int64 { guard let kind, let disk else { return 0 }; return kind.room(on: disk.bytes) }

    func go(_ next: Screen, back: Bool = false) {
        goingBack = back
        // the screen that leaves has to know the direction before it goes
        DispatchQueue.main.async { withAnimation(.soft(0.45)) { self.screen = next } }
    }

    /// Cheetah was picked. A Mac without Apple's developer tools gets them first.
    func pickCheetah() {
        Task { go(await Task.detached { DeveloperTools.installed }.value ? .choose : .tools) }
    }

    /// The step before this one.
    func back() {
        switch screen {
        case .welcome: break
        case .timeline: go(.welcome, back: true)
        case .tools, .choose: go(.timeline, back: true)
        case .check: go(.choose, back: true)
        case .diskType: go(image.map { .check($0) } ?? .choose, back: true)
        case .disk: go(.diskType, back: true)
        case .apps: go(.disk, back: true)
        case .build: go(.apps, back: true)
        case .ready: go(.build, back: true)
        }
    }

    /// The check of the chosen disc. Kept, so going back to it doesn't start it all over.
    private var lastCheck: InstallerCheck?
    func check(of url: URL) -> InstallerCheck {
        if let c = lastCheck, c.image == url { return c }
        let c = InstallerCheck(image: url)
        lastCheck = c
        return c
    }

    func verify(_ url: URL) {
        lastCheck = nil
        image = url
        go(.check(url))
    }

    /// On to the build. When something else was chosen since the last one, that one doesn't count as finished any more.
    private var builtWith: [String]?
    func goBuild() {
        let now = [image?.path ?? "", kind?.rawValue ?? "", disk?.id ?? "", disk?.name ?? "", String(disk?.bytes ?? 0), kind.flatMap { names[$0] } ?? "", upscale ? "" : "plain"] + apps.items.filter { $0.state == .good }.map(\.id.uuidString)
        if builtWith != now || build.state == .stopped || build.state == .failed { build.reset(); builtWith = now }     // back to its start screen; finished work is kept on disk
        go(.build)
    }

    /// The scripts check the disk's name and size again, before anything and right before it is erased, so they can't hit another one.
    func startBuild(_ d: ExternalDisk) {
        guard let image else { return }
        let kind = kind ?? .installerOnly, name = DiskKind.tidy(names[kind] ?? "")
        // a name nobody changed is not passed on: then the installer's volume is called what Apple called the disc
        let more = (name.isEmpty || name == kind.usualName ? [] : [(kind == .startup ? "--disk-name=" : "--installer-name=") + name]) + (upscale ? [] : ["--plain-film"])
        let test = ProcessInfo.processInfo.environment["TL_DISKARGS"].map { ["--disk-args=" + $0] } ?? []                       // made-up disks
        Task {
            await film.stop()
            build.start("/usr/bin/python3", ["-I", "cheetah/release/build_release.py", "--image", image.path, "--disk", d.id, d.name, String(d.bytes), kind.rawValue] + more + test)
        }
    }

    /// Opens on a later screen (testing), always as -name value: -timeline 1, -tools 1 (with -noclt 1: as on a Mac without them), -choose 1, -check IMAGE, -disktype 1, -disk 1, -apps 1, -build IMAGE, -ready 1;
    /// with -kind startup, -fakedisks 1, -files "PATH|PATH" and -verify 1
    private init() {
        let a = CommandLine.arguments
        func value(_ name: String) -> String? { a.firstIndex(of: name).flatMap { $0 + 1 < a.count ? a[$0 + 1] : nil } }
        image = (value("-check") ?? value("-build")).map { URL(fileURLWithPath: $0) }
        if a.contains("-disk") || a.contains("-apps") { kind = value("-kind") == "startup" ? .startup : .installerOnly }
        if a.contains("-timeline") { screen = .timeline }
        if a.contains("-choose") { screen = .choose }
        if a.contains("-tools") { screen = .tools }
        if a.contains("-check"), let image { screen = .check(image) }
        if a.contains("-disktype") { screen = .diskType }
        if a.contains("-disk") { screen = .disk }
        if a.contains("-apps") {
            screen = .apps
            let id = ProcessInfo.processInfo.environment["TL_DISK"]; disk = ExternalDisk.list().first { kind!.fits($0.bytes) && (id == nil || $0.id == id) }
            apps.add((value("-files") ?? "").split(separator: "|").map { URL(fileURLWithPath: String($0)) }, room: roomForApps)
            if a.contains("-verify") { apps.verify(room: roomForApps) }
        }
        if a.contains("-build") { screen = .build }
        if let n = value("-name"), let kind { names[kind] = n }
        if a.contains("-plain") { upscale = false }
        if a.contains("-ready") { screen = .ready; kind = value("-kind") == "startup" ? .startup : .installerOnly }
    }
}

/// The two kinds of disk TenLives makes.
enum DiskKind: String, CaseIterable, Identifiable {
    case installerOnly, startup
    var id: String { rawValue }

    var title: String { self == .installerOnly ? "Installer-Only Disk" : "Installer + Startup Disk" }
    var symbol: String { self == .installerOnly ? "externaldrive" : "internaldrive" }
    var summary: String {
        self == .installerOnly
            ? "Just the installer. Start an Intel Mac from it and install Cheetah on that Mac’s own disk."
            : "The installer, plus a Macintosh HD on the same disk. Install Cheetah there and run it right from this disk."
    }
    /// what it is called when nobody says anything else, and the question for it
    var usualName: String { self == .installerOnly ? "Install Mac OS X" : "Macintosh HD" }
    var nameQuestion: String { self == .installerOnly ? "Name of the installer" : "Name of the Mac OS X disk" }

    /// Mac OS X 10.0 shows 27 characters of a disk's name; “:” and “/” separate folders. Only letters it can show.
    static func typed(_ s: String) -> String { String(s.filter { $0 != ":" && $0 != "/" && !$0.isNewline && String($0).canBeConverted(to: .macOSRoman) && $0.unicodeScalars.allSatisfy { !CharacterSet.controlCharacters.contains($0) } }.prefix(27)) }
    static func tidy(_ s: String) -> String {
        var t = typed(s).trimmingCharacters(in: .whitespaces)
        while t.hasPrefix(".") { t.removeFirst() }                       // (hidden)
        return t
    }

    var need: String { self == .installerOnly ? "4 GB or more required" : "32 GB or more required" }

    /// A “4 GB” stick has a little less than 4 GB on it, a “32 GB” one often 30.
    var minimum: Int64 { self == .installerOnly ? 3_800_000_000 : 29_000_000_000 }
    func fits(_ bytes: Int64) -> Bool { bytes >= minimum }

    /// The installer takes 3.6 GB. A startup disk also needs 12 GB for the system and its working space, and the apps are on it twice
    /// (in the installer and installed).
    func room(on bytes: Int64) -> Int64 {
        let installer: Int64 = 3_600_000_000
        return max(0, self == .installerOnly ? bytes - installer : (bytes - installer - 12_000_000_000) / 2)
    }
}

/// Quitting (or logging out) in the middle of a build: ask, then stop everything it started.
final class AppDelegate: NSObject, NSApplicationDelegate {
    @MainActor static var sure = false                              // the self-test can't press the button
    @MainActor private var sure: Bool { Self.sure }

    func applicationDidFinishLaunching(_ note: Notification) { Task { @MainActor in AppShelf.tidy(); SelfTest.walkIfAsked() } }

    func applicationWillTerminate(_ note: Notification) {
        MainActor.assumeIsolated { Setup.shared.apps.cancelAll(); InstallerCheck.ejectOpened(); Updater.shared.quitting() }
    }

    /// Closing the window lets a build go on; a click on the Dock icon brings the window back.
    func applicationShouldTerminateAfterLastWindowClosed(_ app: NSApplication) -> Bool { MainActor.assumeIsolated { ScriptRunner.active.isEmpty } }

    func applicationShouldTerminate(_ app: NSApplication) -> NSApplication.TerminateReply {
        MainActor.assumeIsolated {
            let runs = ScriptRunner.active
            guard !runs.isEmpty else { return .terminateNow }
            if !sure, runs.contains(where: { $0.state != .stopping }) {
                let a = NSAlert()
                a.messageText = "Stop building and quit?"
                a.informativeText = "Everything finished so far is kept. The next build goes on from there."
                a.addButton(withTitle: "Stop and Quit")
                a.addButton(withTitle: "Cancel")
                guard a.runModal() == .alertFirstButtonReturn else { return .terminateCancel }
            }
            Task {
                for r in runs { await r.stopAndWait() }
                app.reply(toApplicationShouldTerminate: true)
            }
            return .terminateLater
        }
    }
}

/// The main button of a screen.
struct ProminentButton: View {
    let title: String
    var action: () -> Void
    init(_ title: String, action: @escaping () -> Void) { self.title = title; self.action = action }

    var body: some View {
        let b = Button(title, action: action).keyboardShortcut(.defaultAction).controlSize(.large)
        b.prominent()
    }
}

/// The same on every step; Command-[ does it too.
struct BackButton: View {
    var huge = false
    var action: () -> Void
    var body: some View {
        let b = Button("Back", action: action).keyboardShortcut("[", modifiers: .command)
        if huge { b.huge() } else { b.controlSize(.large) }
    }
}

/// Title and one or two lines below it, the same on every setup step.
struct StepHeader: View {
    let title: String
    let text: String
    var body: some View {
        VStack(spacing: 6) {
            Text(title).font(.largeTitle.bold())
            Text(text).font(.title3).ink(.secondary).multilineTextAlignment(.center).frame(maxWidth: 600)
        }
    }
}
