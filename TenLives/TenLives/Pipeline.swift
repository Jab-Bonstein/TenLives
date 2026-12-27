import AppKit

/// Where TenLives' build kit lives (scripts, translator, runtime, prebuilt TenLives parts), and with it everything that is built.
/// The finished app carries it and unpacks it into Application Support; while developing it is this source tree.
/// Override: defaults write com.jab.TenLives Kit /path, or env TENLIVES_KIT.
enum Kit {
    static let root: URL = {
        if let p = ProcessInfo.processInfo.environment["TENLIVES_KIT"] { return URL(fileURLWithPath: p) }
        if let p = UserDefaults.standard.string(forKey: "Kit") { return URL(fileURLWithPath: p) }
        if let inside = Bundle.main.resourceURL?.appendingPathComponent("Kit"), FileManager.default.fileExists(atPath: inside.appendingPathComponent("VERSION").path) { return unpacked(inside) }
        // .../TenLives/TenLives/TenLives/Pipeline.swift -> .../TenLives
        return URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
    }()

    /// The kit of this very app stays, with everything built so far. What another version left is deleted as a whole, so nothing old gets into the new work.
    private static func unpacked(_ inside: URL) -> URL {
        let f = FileManager.default
        let folder = (f.urls(for: .applicationSupportDirectory, in: .userDomainMask).first ?? URL(fileURLWithPath: NSHomeDirectory() + "/Library/Application Support")).appendingPathComponent("TenLives")
        let home = folder.appendingPathComponent("Kit")
        let stamp = home.appendingPathComponent("VERSION"), new = try? Data(contentsOf: inside.appendingPathComponent("VERSION"))
        let same = new != nil && new == (try? Data(contentsOf: stamp))
        if !same, f.fileExists(atPath: home.path), !anotherIsOpen {
            keepLog(of: home)
            try? f.moveItem(at: home, to: folder.appendingPathComponent(leftover + UUID().uuidString))         // at once; deleting thousands of files takes a moment
        }
        deleteLeftovers(in: folder)
        if same { return home }
        do {
            try f.createDirectory(at: home, withIntermediateDirectories: true); try? f.removeItem(at: stamp)
            for n in try f.contentsOfDirectory(atPath: inside.path) where n != "VERSION" && n != "build" && n != "sysroot" {
                let to = home.appendingPathComponent(n); try? f.removeItem(at: to); try f.copyItem(at: inside.appendingPathComponent(n), to: to)
            }
            // an app from the internet carries a mark on every file, and macOS would refuse to start the marked tools
            if let all = f.enumerator(atPath: home.path) { for case let p as String in all { if p == "build" || p == "sysroot" { all.skipDescendants(); continue }; removexattr(home.appendingPathComponent(p).path, "com.apple.quarantine", XATTR_NOFOLLOW) } }
            try new?.write(to: stamp)                                                               // last: an interrupted copy starts over
        } catch { NSLog("TenLives: the kit could not be unpacked: %@", "\(error)") }
        return home
    }
    static func url(_ rel: String) -> URL { root.appendingPathComponent(rel) }

    private static let leftover = "Old ", deleting = DispatchGroup()
    /// a second copy of the app that is open right now may be working in there
    private static var anotherIsOpen: Bool {
        guard let id = Bundle.main.bundleIdentifier else { return false }
        return NSRunningApplication.runningApplications(withBundleIdentifier: id).contains { $0.processIdentifier != getpid() && !$0.isTerminated }
    }
    /// how long everything took the last time: the one thing worth keeping when a build went wrong
    private static func keepLog(of home: URL) {
        let f = FileManager.default, logs = f.urls(for: .libraryDirectory, in: .userDomainMask)[0].appendingPathComponent("Logs/TenLives")
        for (from, to) in [("build/cheetah/build_release.log", "Earlier version.log"), ("build/cheetah/.stamps/trace.tsv", "Earlier version, times.tsv")] where f.fileExists(atPath: home.appendingPathComponent(from).path) {
            try? f.createDirectory(at: logs, withIntermediateDirectories: true)
            let t = logs.appendingPathComponent(to); try? f.removeItem(at: t); try? f.copyItem(at: home.appendingPathComponent(from), to: t)
        }
    }
    /// only the folders set aside above, also those of an app that was quit too early
    private static func deleteLeftovers(in folder: URL) {
        let old = ((try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? []).filter { $0.hasPrefix(leftover) && UUID(uuidString: String($0.dropFirst(leftover.count))) != nil }
        guard !old.isEmpty else { return }
        DispatchQueue.global(qos: .userInitiated).async(group: deleting) {
            func run(_ tool: String, _ args: [String]) {
                let p = Process(); p.executableURL = URL(fileURLWithPath: tool); p.arguments = args; p.standardError = FileHandle.nullDevice; p.standardOutput = FileHandle.nullDevice
                if (try? p.run()) != nil { p.waitUntilExit() }
            }
            for n in old {
                let path = folder.appendingPathComponent(n).path
                for _ in 0..<3 where FileManager.default.fileExists(atPath: path) {
                    run("/bin/rm", ["-rf", path])
                    if FileManager.default.fileExists(atPath: path) { run("/bin/chmod", ["-R", "u+rwX", path]) }        // the disc has folders nobody may write in
                }
            }
        }
    }
    /// the build needs that room, and waits for it
    static func leftoversGone() async { await withCheckedContinuation { c in deleting.notify(queue: .main) { c.resume() } } }
}

/// One step as the scripts report it (build/release-progress.json).
struct PipelineStep: Identifiable, Equatable {
    let id: Int
    let name: String
    let state: String       // waiting / active / done / failed
    let detail: String
    var label = ""          // "8.3 MB/s", for a download
    var left: Double?       // seconds of work, as far as anyone can tell yet
    var lane = "main"       // steps of the same lane follow each other (EvenBar.swift)
    var kept = false        // nothing to do this time
}

struct PipelineProgress: Equatable {
    var steps: [PipelineStep] = []
    var message = ""
    var done = false
    var remaining: Double?      // seconds until everything is finished

    init() {}
    init?(file: URL) {
        guard let d = try? Data(contentsOf: file),
              let j = try? JSONSerialization.jsonObject(with: d) as? [String: Any] else { return nil }
        message = j["message"] as? String ?? ""
        done = j["done"] as? Bool ?? false
        remaining = (j["remaining"] as? NSNumber)?.doubleValue
        steps = (j["steps"] as? [[String: Any]] ?? []).enumerated().map { i, s in
            PipelineStep(id: i, name: s["name"] as? String ?? "", state: s["state"] as? String ?? "waiting",
                         detail: s["detail"] as? String ?? "", label: s["label"] as? String ?? "", left: (s["left"] as? NSNumber)?.doubleValue,
                         lane: s["lane"] as? String ?? "main", kept: s["kept"] as? Bool ?? false)
        }
    }
}

/// Runs a script of the kit, follows its progress files, and can pause, continue or stop it with everything it started.
@MainActor
final class ScriptRunner: ObservableObject {
    enum State: Equatable { case idle, running, paused, stopping, stopped, succeeded, failed }

    @Published private(set) var state = State.idle
    @Published private(set) var stages = PipelineProgress()
    @Published private(set) var lastLines: [String] = []
    /// the steps as the list shows them: a step is finished when its bar is full, which is a moment after its work
    @Published private(set) var shown: [String] = []
    let bars = BarClock()

    /// every run that is still going, so quitting the app can stop them
    static private(set) var active: [ScriptRunner] = []

    private var process: Process?
    private var tree: ProcessTree?
    private var timer: Timer?
    private var awake: NSObjectProtocol?
    private let stagesFile: URL
    private let key: String

    init(stagesFile: URL) {
        self.stagesFile = stagesFile
        key = "Running " + stagesFile.lastPathComponent
        bars.onStates = { [weak self] in self?.shown = $0 }
        bars.going = { [weak self] in self?.state == .running }
    }

    convenience init(stagesFile: String) { self.init(stagesFile: Kit.url(stagesFile)) }

    /// still has programs going (or waiting)
    var busy: Bool { state == .running || state == .paused || state == .stopping }

    func start(_ executable: String, _ args: [String]) {
        guard !busy else { return }
        state = .running
        stages = PipelineProgress(); lastLines = []; shown = []; bars.start()
        Task {
            await stopLeftover(); await Kit.leftoversGone()
            launch(executable, args)
        }
    }

    private func launch(_ executable: String, _ args: [String]) {
        try? FileManager.default.removeItem(at: stagesFile)
        let p = Process()
        p.executableURL = URL(fileURLWithPath: executable)
        p.arguments = args
        p.currentDirectoryURL = Kit.root
        p.environment = ProcessInfo.processInfo.environment.merging(["TENLIVES_APP": "1"]) { $1 }   // it ends itself if the app is gone
        p.standardInput = FileHandle.nullDevice
        let out = Pipe()
        p.standardOutput = out
        p.standardError = out
        out.fileHandleForReading.readabilityHandler = { [weak self] h in
            let data = h.availableData
            if data.isEmpty { h.readabilityHandler = nil; return }
            let text = String(decoding: data, as: UTF8.self)
            Task { @MainActor in
                guard let self else { return }
                self.lastLines = Array((self.lastLines + text.split(separator: "\n").map(String.init)).suffix(6))
            }
        }
        p.terminationHandler = { [weak self] proc in
            let code = proc.terminationStatus
            Task { @MainActor in self?.ended(code) }
        }
        do { try p.run() } catch {
            lastLines = ["Could not start: \(error.localizedDescription)"]; bars.stop(); state = .failed; return
        }
        process = p
        tree = ProcessTree(pid: p.processIdentifier)
        if let r = tree?.root { UserDefaults.standard.set([Int64(r.pid), r.started], forKey: key) }
        Self.active.append(self)
        stayAwake(true)
        // .common: also while someone holds the window or a menu, as the bars' own clock. Otherwise a bar walks to 99% and stands there, unaware that its step is done.
        let t = Timer(timeInterval: 0.25, repeats: true) { [weak self] _ in MainActor.assumeIsolated { self?.poll() } }
        RunLoop.main.add(t, forMode: .common); timer = t
    }

    /// back to the beginning, after a run that failed or was stopped
    func reset() { if !busy { state = .idle; stages = PipelineProgress(); shown = [] } }

    /// Every program of the run stands still where it is, and goes on from there. (Turning the Mac off ends it, like Stop.)
    func pause() {
        guard state == .running, tree != nil else { return }
        for _ in 0..<5 {                                            // whoever was being started just now
            let alive = tree!.update()
            ProcessTree.send(SIGSTOP, to: alive)
            if tree!.update().count == alive.count { break }
        }
        state = .paused
        stayAwake(false)
    }

    func resume() {
        guard state == .paused, tree != nil else { return }
        ProcessTree.send(SIGCONT, to: tree!.update().reversed())    // the first program last, so nobody misses anything
        state = .running
        stayAwake(true)
    }

    /// Asks the script to finish up (it unmounts its disk images), ends everything else, and makes sure nothing is left.
    func stop() {
        guard state == .running || state == .paused, tree != nil else { return }
        if bars.ended { finish(.succeeded); return }                // only its last bar was still filling
        state = .stopping
        Task { await end() }
    }

    func stopAndWait() async {
        stop()
        while busy { await rest(0.1) }
    }

    private func end() async {
        let first = tree!.root
        let before = tree!.update()
        ProcessTree.send(SIGTERM, to: [first]); ProcessTree.send(SIGCONT, to: [first])
        await rest(0.3)
        let others = before.filter { $0 != first }
        ProcessTree.send(SIGTERM, to: others); ProcessTree.send(SIGCONT, to: others)
        let began = Date()
        while true {
            let alive = tree!.update()
            let t = Date().timeIntervalSince(began)
            if alive.isEmpty || t > 40 { break }
            let main = alive.contains(first)
            // the script itself gets time to unmount and put things away; the programs it was running don't need it
            let stubborn = main ? (t > 4 ? alive.filter { others.contains($0) } : []) : (t > 1 ? alive : [])
            ProcessTree.send(SIGKILL, to: t > 25 ? alive : stubborn)
            await rest(0.25)
        }
        poll()
        finish(.stopped)
    }

    private func ended(_ code: Int32) {
        guard state != .stopping, busy else { return }              // stop() waits for the whole family by itself
        poll()
        if code == 4 { finish(.idle); reset(); return }             // Cancel in the password window: as if nothing had been pressed
        guard code == 0 else { finish(code == 143 ? .stopped : .failed); return }
        bars.ended = true
        Task {                                                      // the last bars walk to their 100%
            while busy, !bars.finished { await rest(0.03) }
            if busy, state != .stopping { finish(.succeeded) }
        }
    }

    private func finish(_ s: State) {
        timer?.invalidate(); timer = nil; bars.stop()
        if s != .succeeded { bars.settle() }
        process = nil; tree = nil
        stayAwake(false)
        UserDefaults.standard.removeObject(forKey: key)
        Self.active.removeAll { $0 === self }
        state = s
    }

    /// The app crashed or was forced to quit during a run (perhaps a paused one): two builds at once would spoil each other's files.
    private func stopLeftover() async {
        guard let v = UserDefaults.standard.array(forKey: key) as? [NSNumber], v.count == 2,
              let t = ProcessTree(pid: v[0].int32Value), t.root.started == v[1].int64Value else { return }
        tree = t
        await end()
        state = .running
    }

    /// A build takes a while: the Mac doesn't fall asleep in the middle (the display may), and the bars keep their pace behind other windows.
    private func stayAwake(_ on: Bool) {
        if let a = awake { ProcessInfo.processInfo.endActivity(a); awake = nil }
        if on { awake = ProcessInfo.processInfo.beginActivity(options: [.userInitiated, .idleSystemSleepDisabled, .latencyCritical], reason: "TenLives is working") }
    }

    private func poll() {
        if let s = PipelineProgress(file: stagesFile), s != stages {
            stages = s; bars.remaining = s.remaining
            bars.hear(s.steps.map { BarBoard.Row(state: $0.state, lane: $0.lane, kept: $0.kept, left: $0.left) })
        }
        if state == .running { _ = tree?.update() }                 // remember who belongs to the run
    }
}

/// An external drive (never an internal one; the writer checks again).
struct ExternalDisk: Identifiable, Hashable {
    let id: String              // disk4
    let name: String            // media name, as the writer wants it repeated
    let bytes: Int64
    var volumes: [String] = []  // what is on it now, to recognize it by
    var formatted = true        // false: brand new or wiped, there is nothing at all on it
    var sizeText: String { ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file) }

    var contents: String {
        if !volumes.isEmpty { return "Has " + listed(volumes.map { "“\($0)”" }) + " on it" }
        return formatted ? "Has something on it that this Mac can’t read" : "Empty, not formatted"
    }

    /// the same drive again (the number changes when it is plugged in again)
    func same(as o: ExternalDisk) -> Bool { name == o.name && bytes == o.bytes && volumes == o.volumes }

    /// it was stopped in the middle: what was on it is gone, but it is still the only drive of this name and size
    func wiped(in all: [ExternalDisk]) -> ExternalDisk? { let a = all.filter { $0.name == name && $0.bytes == bytes }; return a.count == 1 ? a[0] : a.first { $0.id == id } }

    /// Whole drives, whatever is on them: Mac, Windows, Linux or nothing at all. Asks diskutil; takes a moment, so not on the main thread.
    static func list() -> [ExternalDisk] {
        if CommandLine.arguments.contains("-fakedisks") {           // pictures and tests
            return [ExternalDisk(id: "disk90", name: "SanDisk Ultra", bytes: 4_004_511_744, volumes: ["Untitled"]),
                    ExternalDisk(id: "disk91", name: "Kingston DataTraveler", bytes: 30_943_995_904, volumes: ["Photos", "Backup"]),
                    ExternalDisk(id: "disk92", name: "Old Stick", bytes: 2_013_265_920, volumes: [], formatted: false)]
        }
        func plist(_ args: [String]) -> [String: Any]? {
            let p = Process(); p.executableURL = URL(fileURLWithPath: "/usr/sbin/diskutil"); p.arguments = args
            let o = Pipe(); p.standardOutput = o; p.standardError = FileHandle.nullDevice
            guard (try? p.run()) != nil else { return nil }
            let d = o.fileHandleForReading.readDataToEndOfFile(); p.waitUntilExit()
            return try? PropertyListSerialization.propertyList(from: d, format: nil) as? [String: Any]
        }
        let scope = CommandLine.arguments.contains("-anydisk") ? ["virtual"] : ["external", "physical"]        // tests: disk images
        guard let whole = plist(["list", "-plist"] + scope)?["WholeDisks"] as? [String], !whole.isEmpty,
              let all = plist(["list", "-plist"])?["AllDisksAndPartitions"] as? [[String: Any]] else { return [] }
        return whole.compactMap { d in
            guard let i = plist(["info", "-plist", d]), (i["Internal"] as? Bool) == false else { return nil }
            let e = all.first { $0["DeviceIdentifier"] as? String == d }
            var parts = (e?["Partitions"] as? [[String: Any]] ?? []) + (e.map { [$0] } ?? [])
            let used = parts.contains { !($0["Content"] as? String ?? "").isEmpty }
            // APFS volumes are listed under a disk of their own, which names the partition it lives in
            for a in all {
                let stores = (a["APFSPhysicalStores"] as? [[String: Any]] ?? []).compactMap { $0["DeviceIdentifier"] as? String }
                if stores.contains(where: { $0 == d || $0.hasPrefix(d + "s") }) {
                    parts += (a["APFSVolumes"] as? [[String: Any]] ?? []).filter { ($0["OSInternal"] as? Bool) != true }
                }
            }
            let names = parts.filter { ($0["Content"] as? String) != "EFI" }.compactMap { $0["VolumeName"] as? String }.filter { !$0.isEmpty }
            return ExternalDisk(id: d, name: (i["MediaName"] as? String).flatMap { $0.isEmpty ? nil : $0 } ?? d,
                                bytes: (i["TotalSize"] as? NSNumber)?.int64Value ?? 0, volumes: names, formatted: used)
        }
    }
}
