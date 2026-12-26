import AppKit
import SwiftUI

/// Apple's Command Line Developer Tools: the compiler and the Python the Build runs on. Macs come without them.
enum DeveloperTools {
    /// Looks only at files: running clang or python3 without the tools would open Apple's own dialog.
    static var installed: Bool {
        if CommandLine.arguments.contains("-noclt") { return pretendInstalled }
        let f = FileManager.default, tools = "/Library/Developer/CommandLineTools/usr/bin/"
        if f.isExecutableFile(atPath: tools + "clang"), f.isExecutableFile(atPath: tools + "python3") { return true }
        // Xcode has them too, once its license is agreed to
        guard let dev = output("/usr/bin/xcode-select", ["-p"])?.trimmingCharacters(in: .whitespacesAndNewlines),
              f.isExecutableFile(atPath: dev + "/Toolchains/XcodeDefault.xctoolchain/usr/bin/clang") else { return false }
        return output("/usr/bin/clang", ["--version"]) != nil
    }
    nonisolated(unsafe) static var pretendInstalled = false

    /// what a program prints, or nil when it fails
    static func output(_ program: String, _ args: [String]) -> String? {
        let p = Process(); p.executableURL = URL(fileURLWithPath: program); p.arguments = args
        let o = Pipe(); p.standardOutput = o; p.standardError = FileHandle.nullDevice; p.standardInput = FileHandle.nullDevice
        guard (try? p.run()) != nil else { return nil }
        let d = o.fileHandleForReading.readDataToEndOfFile(); p.waitUntilExit()
        return p.terminationStatus == 0 ? String(decoding: d, as: UTF8.self) : nil
    }
}

/// Installs them through macOS's own software update, which is where Apple's dialog gets them too, but with a progress bar here.
@MainActor
final class ToolsInstaller: ObservableObject {
    enum State: Equatable { case idle, working, done, failed(String) }
    @Published private(set) var state = State.idle
    @Published private(set) var pace = EvenPace()
    @Published private(set) var step = ""
    /// Apple's own dialog was asked for: we only wait for the tools to appear
    @Published private(set) var waiting = false

    private var process: Process?
    private var line = 0.0
    private let log = FileManager.default.temporaryDirectory.appendingPathComponent("TenLives-tools.log")

    /// What macOS runs as administrator. The marker file makes software update offer the tools; the newest version is taken.
    private static let script = """
    M=/tmp/.com.apple.dt.CommandLineTools.installondemand.in-progress
    /usr/bin/touch $M
    echo @look
    A=$(/usr/sbin/softwareupdate -l 2>/dev/null)
    L=$(echo "$A" | /usr/bin/sed -n 's/^.*Label: \\(Command Line Tools.*\\)$/\\1/p' | /usr/bin/sort -V | /usr/bin/tail -1)
    [ -n "$L" ] || { /bin/rm -f $M; echo @none; exit 3; }
    S=$(echo "$A" | /usr/bin/grep -A2 -F "Label: $L" | /usr/bin/sed -n 's/.*Size: \\([0-9]*\\)K.*/\\1/p' | /usr/bin/head -1)
    echo "@size ${S:-550000}"
    sum() { /usr/bin/du -sk "$@" 2>/dev/null | /usr/bin/awk '{ s += $1 } END { print s + 0 }'; }
    /usr/sbin/softwareupdate -i "$L" --verbose & P=$!
    while /bin/kill -0 $P 2>/dev/null; do
      echo "@at $(sum /Library/Updates /private/var/folders/zz/*/C/softwareupdated) $(sum /Library/InstallerSandboxes/.PKInstallSandboxManager*/*.activeSandbox/Root)"
      /bin/sleep 1
    done
    wait $P; R=$?
    /bin/rm -f $M
    exit $R
    """
    /// -noclt: nothing is installed, the same words come from here. A line that isn't steady, and an installation with quick and slow stretches.
    private static let pretend = """
    echo @look; sleep ${TL_LOOK:-9}; echo "@size 540000"
    for i in 0 30 70 95 160 230 260 310 390 440 500 540; do echo "@at ${i}000 0"; sleep 0.8; done; echo Downloaded
    for i in 20 60 200 330 360 400 520 700 900 1000 1180 1300 1350; do echo "@at 540000 ${i}000"; sleep ${TL_PRETEND:-2.8}; done; sleep 6
    """

    func install() {
        guard state != .working else { return }
        state = .working; pace = EvenPace(); step = "Waiting for your password"; waiting = false
        FileManager.default.createFile(atPath: log.path, contents: nil)
        let p = Process()
        let quoted = { (s: String) in "'" + s.replacingOccurrences(of: "'", with: "'\\''") + "'" }
        if CommandLine.arguments.contains("-noclt") {
            p.executableURL = URL(fileURLWithPath: "/bin/sh"); p.arguments = ["-c", "{ \(Self.pretend); } > \(quoted(log.path)) 2>&1"]
        } else {
            let cmd = "/bin/sh -c \(quoted(Self.script)) > \(quoted(log.path)) 2>&1"
            let text = cmd.replacingOccurrences(of: "\\", with: "\\\\").replacingOccurrences(of: "\"", with: "\\\"").replacingOccurrences(of: "\n", with: "\\n")
            p.executableURL = URL(fileURLWithPath: "/usr/bin/osascript")
            p.arguments = ["-e", "do shell script \"\(text)\" with prompt \"TenLives wants to install Apple’s Command Line Developer Tools.\" with administrator privileges"]
        }
        let err = Pipe(); p.standardError = err; p.standardOutput = FileHandle.nullDevice
        do { try p.run() } catch { state = .failed("The installation could not be started."); return }
        process = p; let awake = ProcessInfo.processInfo.beginActivity(options: [.userInitiated, .idleSystemSleepDisabled, .latencyCritical], reason: "Installing the Command Line Developer Tools")
        Task {
            defer { ProcessInfo.processInfo.endActivity(awake) }
            var written: [String: Int] = [:], next = EvenPace(), plan = ToolsPlan(speed: await Task.detached { ToolsPlan.measure() }.value), last = ProcessInfo.processInfo.systemUptime, read = 0.0
            while p.isRunning || (p.terminationStatus == 0 && !pace.full) {                 // done: the bar walks to its 100%
                await rest(1.0 / 60)
                let now = ProcessInfo.processInfo.systemUptime, dt = min(0.5, now - last); last = now
                if now - read > 0.25, let t = try? String(contentsOf: log, encoding: .utf8) { read = now; plan.hear(t, at: now); if step != plan.step, !plan.step.isEmpty { if step == "Waiting for your password" { Task { line = await ToolsPlan.line() } }; step = plan.step } }
                plan.line = line
                next.move(by: dt, left: plan.left(at: now), done: !p.isRunning, spare: (0.08, 6), limit: 4); BarDiary.note("tools", next, &written)
                if next.percent != pace.percent || abs(next.shown - pace.shown) > 0.0008 || next.speed != 0 && pace.speed == 0 { pace = next }
            }
            let said = String(decoding: err.fileHandleForReading.availableData, as: UTF8.self)
            process = nil
            if CommandLine.arguments.contains("-noclt") { DeveloperTools.pretendInstalled = p.terminationStatus == 0 }
            let ok = await Task.detached { DeveloperTools.installed }.value
            if ok { pace = .finished; state = .done }
            else if said.contains("-128") { state = .idle }                     // Cancel in the password window
            else { state = .failed("macOS could not install the tools. Check the internet connection and try again, or let Apple’s own installer do it.") }
        }
    }

    /// The dialog that running clang would open. Nothing says how far it is, so just wait for the tools.
    func useApplesInstaller() {
        waiting = true; state = .idle
        _ = DeveloperTools.output("/usr/bin/xcode-select", ["--install"])
        Task {
            while waiting {
                await rest(2)
                if await Task.detached(operation: { DeveloperTools.installed }).value { waiting = false; state = .done }
            }
        }
    }
    func stopWaiting() { waiting = false }
}

/// How long the installation still takes: bytes that have arrived, then bytes that are unpacked, both counted by the script above.
struct ToolsPlan {
    private(set) var step = ""
    private var size = 0.0, got = 0.0, first = -1.0, unpacked = 0.0, seen = 0
    private var began = 0.0, unpacking = 0.0, settled = 0.0, grew = 0.0
    private static let grows = 2.5              // unpacked they take 2.5 times the room (1,350 MB of 538)
    let speed: Double
    var line = 0.0                              // measured before the download begins
    private var asked = 0.0
    init(speed: Double) { self.speed = speed }

    /// KB a second that come from Apple right now, from a few MB of a file the build reads later anyway; 0 when that says nothing
    static func line() async -> Double {
        if CommandLine.arguments.contains("-noclt") { return 45_000 }
        var q = URLRequest(url: URL(string: "https://updates.cdn-apple.com/2021/macos/041-7683-20210614-E610947E-C7CE-46EB-8860-D26D71F0D3EA/InstallMacOSX.dmg")!, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 8)
        q.setValue("bytes=0-6291455", forHTTPHeaderField: "Range"); q.setValue("TenLives", forHTTPHeaderField: "User-Agent")
        let t = ProcessInfo.processInfo.systemUptime
        return await withCheckedContinuation { c in
            URLSession(configuration: .ephemeral).dataTask(with: q) { d, a, _ in
                let n = (a as? HTTPURLResponse)?.statusCode == 206 ? Double(d?.count ?? 0) : 0
                c.resume(returning: n / 1024 / max(0.05, ProcessInfo.processInfo.systemUptime - t))
            }.resume()
        }
    }

    /// seconds a megabyte takes to be unpacked and put in its place: about 0.03 on an M4, and as much longer as this Mac is slower at the same sort of work
    static func measure() -> Double {
        var x: UInt64 = 7
        let d = Data((0..<400_000).map { i in if i % 3 == 0 { x = x &* 6364136223846793005 &+ 1442695040888963407 }; return UInt8(truncatingIfNeeded: x >> 33 & 0x3f) }) as NSData
        guard let z = try? d.compressed(using: .lzma) else { return 0.08 }
        let t = ProcessInfo.processInfo.systemUptime; _ = try? z.decompressed(using: .lzma); return min(0.3, max(0.02, 0.03 * (ProcessInfo.processInfo.systemUptime - t) / 0.005))
    }

    mutating func hear(_ t: String, at now: Double) {
        guard t.contains("@look") else { return }
        if step.isEmpty { step = "Asking Apple for the newest version"; asked = now }
        let all = t.split(whereSeparator: { $0 == "\n" || $0 == "\r" })
        for l in all.dropFirst(seen) {
            let w = l.split(separator: " ")
            if w.first == "@size", w.count > 1 { size = max(50_000, Double(w[1]) ?? 550_000); began = now; step = "Downloading" }
            if w.first == "@at", w.count > 2, let a = Double(w[1]), let b = Double(w[2]) {
                if first < 0 { first = a }
                if a - first > got { got = min(size, a - first) }
                if b > unpacked { if unpacking == 0 { unpacking = now; step = "Installing" }; unpacked = b; grew = now }
            }
            if l.hasPrefix("Downloaded") || l.hasPrefix("Installing") { got = size; if settled == 0 { settled = now }; step = "Installing" }
        }
        seen = all.count
    }

    /// nil while nobody knows
    func left(at now: Double) -> Double? {
        let size = self.size > 0 ? self.size : 550_000, whole = size * Self.grows, planned = whole / 1000 * speed, after = 4 + planned * 0.15
        if unpacking > 0 {
            let did = now - unpacking, part = min(0.97, unpacked / whole), quiet = now - grew
            let own = did / max(0.02, part), w = min(1, part / 0.12)
            return max(0.25 * quiet, (own * w + planned * (1 - w)) * (1 - part) - quiet) + after
        }
        if got >= size { return max(planned * 0.5, planned - (now - settled)) + after }
        guard began > 0 else { return line > 0 && asked > 0 ? max(2, 12 - (now - asked)) + size / line * 1.2 + planned + after : nil }
        let e = now - began, plan = line > 0 ? size / line * 1.2 : 0
        guard got > size * 0.005, e > 1 else { return plan > 0 ? max(plan * 0.5, plan - e) + planned + after : e > 12 ? 300 : nil }
        let own = e / got * size, w = plan > 0 ? min(1, max(e / 12, got / size / 0.2)) : 1
        return max(own * w + plan * (1 - w) - e, 0.3 * (size - got) / size * own) + planned + after
    }
}

/// Shown after picking Cheetah, only on a Mac without the tools.
struct ToolsView: View {
    @ObservedObject var tools: ToolsInstaller
    var onBack: () -> Void = {}
    var onContinue: () -> Void = {}

    var body: some View {
        VStack(spacing: 0) {
            Image(systemName: tools.state == .done ? "checkmark.circle.fill" : "hammer.fill")
                .font(.system(size: 62, weight: .semibold))
                .ink(tools.state == .done ? .green : .tint)
                .swappingSymbol()
                .frame(height: 80)
                .padding(.top, 74)
            StepHeader(title: tools.state == .done ? "The Tools Are Installed" : "Install the Command Line Developer Tools",
                       text: tools.state == .done ? "This Mac is ready to build Cheetah."
                             : "You need to install Apple’s Command Line Developer Tools before TenLives can build Cheetah on this Mac. They are free and take about 1.5 GB.")
                .padding(.top, 14)

            Group {
                if tools.state == .working {
                    VStack(spacing: 10) {
                        Bar(value: tools.pace.shown)
                        HStack {
                            Text(tools.step)
                            Spacer()
                            Text("\(tools.pace.percent)%").steadyDigits()
                        }
                        .font(.system(size: 15, weight: .medium)).ink(.secondary)
                    }
                    .frame(width: 620)
                } else if tools.waiting {
                    HStack(spacing: 10) { ProgressView().controlSize(.small); Text("Waiting for Apple’s installer to finish…") }.font(.callout).ink(.secondary)
                } else if case .failed(let why) = tools.state {
                    VStack(spacing: 8) {
                        Text(why).font(.callout).ink(.red).multilineTextAlignment(.center)
                        Button("Use Apple’s Installer") { tools.useApplesInstaller() }.buttonStyle(.link)
                    }
                } else if tools.state == .idle {
                    Text("macOS asks for your password. Installing them means you agree to [Apple’s license](https://www.apple.com/legal/sla/docs/xcode.pdf).")
                        .font(.callout).ink(.secondary).multilineTextAlignment(.center)
                }
            }
            .frame(maxWidth: tools.state == .working ? 620 : 440)
            .padding(.top, 34)

            Spacer(minLength: 0)
            HStack(spacing: 12) {
                BackButton { tools.stopWaiting(); onBack() }.disabled(tools.state == .working)
                if tools.state == .done { ProminentButton("Continue", action: onContinue) }
                else if case .failed = tools.state { ProminentButton("Try Again") { tools.install() } }
                else { ProminentButton(tools.state == .working ? "Installing…" : "Install") { tools.install() }.disabled(tools.state == .working || tools.waiting) }
            }
            .padding(.bottom, 24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .animation(.soft(0.25), value: tools.state)
    }
}
