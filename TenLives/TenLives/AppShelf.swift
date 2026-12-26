import AppKit
import SwiftUI
import UniformTypeIdentifiers

/// The apps the user wants on the new system: what they are, whether they fit, and what the checker (cheetah/release/app_check.py) says.
@MainActor
final class AppShelf: ObservableObject {
    struct Report: Equatable {
        struct Check: Equatable, Identifiable { let id: Int; let title: String; let ok: Bool; let detail: String }
        var ok = false
        var name = "", version = "", reason = ""
        var checks: [Check] = []
        var notes: [String] = []
        var bytes: Int64 = 0
        var stage: String?
        var json: [String: AnyHashable] = [:]       // handed back to the script that copies the app
    }

    enum State: Equatable { case waiting, checking(String), good, bad(String) }

    struct Item: Identifiable, Equatable {
        let id = UUID()
        let url: URL
        var bytes: Int64                            // as dropped; unpacked once it is checked
        var state = State.waiting
        var report: Report?
        var icon: NSImage?                          // the app's own, once it is unpacked
        var from: String?                           // the archive it was found in, with others
        var holds: [UUID] = []                      // work folders its files are in, besides its own

        var name: String {
            guard let r = report, !r.name.isEmpty else {        // “FileMaker Pro 5.5 X Trial” has no extension, whatever comes after its dot
                let e = url.pathExtension.lowercased(), n = url.lastPathComponent
                if n.hasSuffix(" contents") { return String(n.dropLast(9)) }                // an archive inside an archive
                return AppShelf.archives.contains(e) || AppShelf.bundles.contains(e) ? url.deletingPathExtension().lastPathComponent : n
            }
            let v = r.version.hasPrefix(r.name) ? r.version.dropFirst(r.name.count).trimmingCharacters(in: .whitespaces) : r.version     // “StockManager 1.0b1” is its version
            return v.isEmpty || r.name.contains(v) ? r.name : "\(r.name) \(v)"
        }
    }

    @Published private(set) var items: [Item] = []
    @Published private(set) var refused: String?            // why something wasn't added
    @Published private(set) var measuring = false
    @Published private(set) var staging = false

    private var adding: Task<Void, Never>?
    private var running: [UUID: Process] = [:]
    nonisolated static var workFolder: URL { Kit.url("build/appcheck") }

    var checking: Bool { items.contains { if case .checking = $0.state { return true }; return false } }
    var unchecked: Int { items.filter { $0.state == .waiting }.count }

    /// Good apps that don't fit any more once unpacked (an archive is smaller than what is in it): the last ones in the list.
    func leftOut(room: Int64) -> Set<UUID> {
        var used: Int64 = 0, out = Set<UUID>()
        for i in items where i.state == .good {
            if used + i.bytes > room { out.insert(i.id) } else { used += i.bytes }
        }
        return out
    }

    func used(room: Int64) -> Int64 {
        let out = leftOut(room: room)
        return items.reduce(0) { sum, i in
            if case .bad = i.state { return sum }
            return out.contains(i.id) ? sum : sum + i.bytes
        }
    }

    // MARK: - adding

    func add(_ urls: [URL], room: Int64) {
        refused = nil
        let before = adding
        measuring = true
        adding = Task {
            await before?.value
            var full: [String] = [], left: Int64 = 0
            var all: [URL] = []
            for u in urls { all += await Self.spread(u) }
            for u in all {
                let path = u.standardizedFileURL.resolvingSymlinksInPath()
                guard !items.contains(where: { $0.url == path }) else { continue }
                let bytes = await Task.detached { Self.size(of: path) }.value
                left = max(0, room - used(room: room))
                if bytes > left { full.append(path.lastPathComponent); continue }
                items.append(Item(url: path, bytes: bytes))
            }
            if let f = full.first {
                refused = (full.count == 1 ? "“\(f)” doesn’t fit" : "“\(f)” and \(full.count - 1) more don’t fit")
                    + ": there is room for \(ByteCountFormatter.string(fromByteCount: left, countStyle: .file)) more on this disk."
            }
            measuring = false
        }
    }

    func remove(_ id: UUID) {
        running[id]?.terminate()
        items.removeAll { $0.id == id }
        refused = nil
        sweep()
    }

    private(set) var twice: [String] = []           // apps that came more than once
    var twiceText: String? {
        twice.isEmpty ? nil : Set(twice).count == 1 ? "\(twice[0]) was in there more than once. It is added once." : "\(Set(twice).count) apps were in there more than once. Each is added once."
    }
    private var made: Set<UUID> = []                // work folders that exist
    /// Throws away the unpacked files no row needs any more. (Several rows can come from one archive.)
    private func sweep() {
        let needed = Set(items.flatMap { i -> [UUID] in
            if case .bad = i.state { return [] }
            return [i.id] + i.holds
        }).union(running.keys)
        let old = made.subtracting(needed)
        made.subtract(old)
        let folders = old.map { Self.workFolder.appendingPathComponent($0.uuidString) }
        Task.detached { for f in folders { try? FileManager.default.removeItem(at: f) } }
    }

    /// A folder can hold any mix of apps, archives and more folders: every one gets its own row. A folder with one app and its files stays one.
    nonisolated private static func spread(_ url: URL) async -> [URL] {
        var dir: ObjCBool = false
        guard FileManager.default.fileExists(atPath: url.path, isDirectory: &dir), dir.boolValue, !bundles.contains(url.pathExtension.lowercased()),
              !FileManager.default.fileExists(atPath: url.appendingPathComponent("Contents").path) else { return [url] }
        let p = script("--units", url.path)
        let found = Box<[String]>([])
        await lines(of: p) { j in if let u = j["units"] as? [String] { found.value = u } }
        return found.value.isEmpty ? [url] : found.value.map { URL(fileURLWithPath: $0) }
    }

    private final class Box<T>: @unchecked Sendable { var value: T; init(_ v: T) { value = v } }

    /// cheetah/release/app_check.py
    nonisolated private static func script(_ args: String...) -> Process {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/python3")
        p.arguments = ["-I", Kit.url("cheetah/release/app_check.py").path] + args
        p.currentDirectoryURL = Kit.root
        return p
    }

    nonisolated fileprivate static let bundles: Set = ["app", "pkg", "mpkg"]
    nonisolated fileprivate static let archives: Set = ["smi", "img", "dmg", "iso", "toast", "cdr", "bin", "hqx", "sit", "sitx", "sea", "cpt", "zip", "7z", "rar", "tar", "gz", "tgz", "bz2", "tbz", "xz", "txz", "pax"]

    nonisolated static func size(of url: URL) -> Int64 {
        let keys: Set<URLResourceKey> = [.totalFileSizeKey, .isDirectoryKey]
        func one(_ u: URL) -> Int64 { Int64((try? u.resourceValues(forKeys: keys))?.totalFileSize ?? 0) }
        guard (try? url.resourceValues(forKeys: keys))?.isDirectory == true,
              let e = FileManager.default.enumerator(at: url, includingPropertiesForKeys: Array(keys)) else { return one(url) }
        return e.reduce(Int64(0)) { $0 + (($1 as? URL).map(one) ?? 0) }
    }

    // MARK: - checking

    /// Unpacks and checks every app that isn't checked yet, a few at a time. An archive with several apps becomes several rows, which are checked in turn.
    func verify(room: Int64) {
        refused = nil
        twice = []
        Task {
            await adding?.value
            var todo = items.filter { $0.state == .waiting }.map(\.id)
            for id in todo { set(id) { $0.state = .checking("Waiting…") } }
            let atOnce = min(4, max(1, ProcessInfo.processInfo.activeProcessorCount / 2))
            await withTaskGroup(of: [UUID].self) { group in
                var busy = 0
                while busy > 0 || !todo.isEmpty {
                    while busy < atOnce, !todo.isEmpty {
                        let id = todo.removeFirst()
                        busy += 1
                        group.addTask { await self.check(id, room: room) }
                    }
                    if let more = await group.next() { busy -= 1; todo = more + todo }
                }
            }
        }
    }

    private func set(_ id: UUID, _ change: (inout Item) -> Void) {
        if let i = items.firstIndex(where: { $0.id == id }) { change(&items[i]) }
    }

    /// Returns the rows that took this one's place, when there are several apps in it.
    private func check(_ id: UUID, room: Int64) async -> [UUID] {
        guard let item = items.first(where: { $0.id == id }) else { return [] }          // removed while it was waiting
        let work = Self.workFolder.appendingPathComponent(id.uuidString)
        try? FileManager.default.createDirectory(at: work, withIntermediateDirectories: true)
        made.insert(id)
        let p = Self.script(item.url.path, work.path, "--split", "--limit", String(max(4 << 30, room)))
        running[id] = p
        set(id) { $0.state = .checking("Unpacking") }
        let report = Box<Report?>(nil), units = Box<[String]>([])
        await Self.lines(of: p) { j in
            if let now = j["now"] as? String {
                Task { @MainActor in self.set(id) { if case .checking = $0.state { $0.state = .checking(now) } } }
            }
            if let r = j["result"] as? [String: AnyHashable] { report.value = Self.read(r) }
            if let u = j["units"] as? [String] { units.value = u }
        }
        running[id] = nil
        defer { sweep() }
        guard let at = items.firstIndex(where: { $0.id == id }) else { return [] }
        if !units.value.isEmpty {
            let paths = units.value
            let sizes = await Task.detached { paths.map { Self.size(of: URL(fileURLWithPath: $0)) } }.value
            guard let at = items.firstIndex(where: { $0.id == id }) else { return [] }
            let rows = zip(paths, sizes).map { path, bytes in
                Item(url: URL(fileURLWithPath: path), bytes: bytes, state: .checking("Waiting…"), from: item.from ?? item.url.lastPathComponent, holds: item.holds + [id])
            }
            items.replaceSubrange(at...at, with: rows)
            return rows.map(\.id)
        }
        guard let r = report.value else { items[at].state = .bad("TenLives couldn’t check it"); return [] }
        if r.ok, let same = r.json["same"] as? String, let first = items.first(where: { $0.id != id && $0.state == .good && $0.report?.json["same"] as? String == same }) {
            items.remove(at: at)                            // the very same app, a second time
            twice.append(first.name)
            return []
        }
        items[at].report = r
        items[at].icon = (r.json["icon"] as? String).flatMap { try? Data(contentsOf: URL(fileURLWithPath: $0)) }.flatMap(NSImage.init(data:)).flatMap { $0.isValid ? $0 : nil }
        if r.ok {
            items[at].bytes = r.bytes
            items[at].state = .good
            if items[at].icon == nil { items[at].icon = NSWorkspace.shared.icon(for: .applicationBundle) }        // it has none of its own
        } else { items[at].state = .bad(r.reason) }
        return []
    }

    nonisolated private static func read(_ r: [String: AnyHashable]) -> Report {
        var o = Report()
        o.ok = r["ok"] as? Bool ?? false
        o.name = r["name"] as? String ?? ""
        o.version = r["version"] as? String ?? ""
        o.reason = r["reason"] as? String ?? "It can’t run on Mac OS X 10.0"
        o.notes = r["notes"] as? [String] ?? []
        o.bytes = (r["bytes"] as? NSNumber)?.int64Value ?? 0
        o.stage = r["stage"] as? String
        o.checks = (r["checks"] as? [[String: AnyHashable]] ?? []).enumerated().map { n, c in
            .init(id: n, title: c["title"] as? String ?? "", ok: c["ok"] as? Bool ?? false, detail: c["detail"] as? String ?? "")
        }
        o.json = r
        return o
    }

    /// Runs a script that writes one JSON object per line, and hands over each one as it comes (off the main thread).
    nonisolated private static func lines(of p: Process, _ each: @escaping ([String: Any]) -> Void) async {
        let out = Pipe()
        p.standardOutput = out
        p.standardError = FileHandle.nullDevice
        p.standardInput = FileHandle.nullDevice
        await withCheckedContinuation { (done: CheckedContinuation<Void, Never>) in
            DispatchQueue.global(qos: .userInitiated).async {
                defer { done.resume() }
                guard (try? p.run()) != nil else { return }
                var rest = Data()
                while true {
                    let d = out.fileHandleForReading.availableData
                    if d.isEmpty { break }
                    rest.append(d)
                    while let n = rest.firstIndex(of: 10) {
                        if let j = try? JSONSerialization.jsonObject(with: rest[rest.startIndex..<n]) as? [String: Any] { each(j) }
                        rest = Data(rest[(n + 1)...])
                    }
                }
                p.waitUntilExit()
            }
        }
    }

    // MARK: - handing them to the build

    /// Puts the good apps where the build picks them up (build/cheetah/extras), and takes away the ones an earlier build put there.
    func stage(room: Int64) async -> Bool {
        staging = true
        defer { staging = false }
        let out = leftOut(room: room)
        let good = items.filter { $0.state == .good && !out.contains($0.id) }.compactMap { $0.report?.json }
        let list = Self.workFolder.appendingPathComponent("items.json")
        try? FileManager.default.createDirectory(at: Self.workFolder, withIntermediateDirectories: true)
        guard let d = try? JSONSerialization.data(withJSONObject: good), (try? d.write(to: list)) != nil else { return false }
        let p = Self.script("--stage", Kit.url("build/cheetah/extras").path, list.path)
        await Self.lines(of: p) { _ in }
        let ok = !p.isRunning && p.terminationReason == .exit && p.terminationStatus == 0
        refused = ok ? nil : "The apps could not be copied. Is this Mac’s disk full?"
        return ok
    }

    func cancelAll() { for p in running.values { p.terminate() } }

    /// Unpacked copies from the last time the app ran.
    static func tidy() {
        let old = (try? FileManager.default.contentsOfDirectory(at: workFolder, includingPropertiesForKeys: nil)) ?? []
        let mine = Set(Setup.shared.apps.made.map(\.uuidString))
        Task.detached { for f in old where !mine.contains(f.lastPathComponent) { try? FileManager.default.removeItem(at: f) } }
    }
}
