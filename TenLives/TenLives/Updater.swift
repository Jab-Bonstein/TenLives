import AppKit
import CryptoKit
import SwiftUI

/// New versions of the app. TenLives asks GitHub for a small signed list (updates/app-1.txt in the repository) when it is opened and whenever it comes back to
/// the first screen, and offers a newer version there and nowhere else: never while a disk is being made. Update downloads the zip, checks it, puts the new app
/// in the place of this one and opens it.
///
/// The list, written by tools/release/app_update.sh:
///     tenlives-app 1
///     version 1.0.7
///     macos 11.0
///     zip SIZE SHA256 https://…
///     - a new feature, one line each; none at all when the version only fixes things
///     signature BASE64            (ECDSA P-256 over everything before this line)
/// Only the holder of the private key can offer anything, whoever gets at the files on GitHub.
@MainActor
final class Updater: ObservableObject {
    static let shared = Updater()

    struct Release: Equatable { var version = "", macOS = "11.0", size: Int64 = 0, sha256 = "", zip: URL?, notes: [String] = [] }
    enum State: Equatable { case offered, working, leaving, failed(String, settings: Bool) }

    @Published var showing = false
    @Published private(set) var state = State.offered
    @Published private(set) var found: Release?
    @Published private(set) var pace = EvenPace()

    static let version = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "0"
    static let downloadPage = URL(string: "https://github.com/Jab-Bonstein/TenLives/releases/latest")!
    nonisolated private static let testList = ProcessInfo.processInfo.environment["TL_UPDATES"]      // (tests: another list, signed with the same key)
    nonisolated private static let list = URL(string: testList ?? "https://raw.githubusercontent.com/Jab-Bonstein/TenLives/main/updates/app-1.txt")!
    nonisolated private static let key = Data(base64Encoded: "BE1mJuookUcpnkXHiLzeuHcH8XsIpjYAiLrCxBqeIW7K3BuRkWP2OkRPGiLj/iou0NSx47926tmQRzPvwKlOoog=")!

    // MARK: looking

    private var asked: Double?, asking = false, notNow = false

    /// The first screen has just come up.
    func look() {
        guard Self.isRelease, !notNow else { return }
        if found != nil { return offer() }
        guard !asking, asked.map({ ProcessInfo.processInfo.systemUptime - $0 > 600 }) ?? true else { return }
        asking = true
        Task {
            let answer = await Self.newest()
            asking = false
            guard let answer else { return }                // no internet: the next time
            asked = ProcessInfo.processInfo.systemUptime
            if Self.isNewer(answer.version), Self.fits(answer.macOS) { found = answer; offer() }
        }
    }

    /// Only on the first screen, and only when nothing is going on that quitting would break.
    private func offer() {
        let s = Setup.shared
        guard !showing, s.screen == .welcome, ScriptRunner.active.isEmpty, s.tools.state != .working, !s.apps.measuring, !s.apps.staging, !ReportWindow.isOpen, !Kit.anotherIsOpen else { return }
        state = .offered; showing = true
    }

    /// The finished app, not one from Xcode; and in tests only with a list of their own.
    private static var isRelease: Bool {
        guard let kit = Bundle.main.resourceURL?.appendingPathComponent("Kit/VERSION").path, FileManager.default.fileExists(atPath: kit) else { return false }
        return testList != nil || !CommandLine.arguments.contains("-walk")
    }
    static func isNewer(_ v: String) -> Bool { v.compare(version, options: .numeric) == .orderedDescending }
    private static func fits(_ v: String) -> Bool {
        let n = v.split(separator: ".").map { Int($0) ?? 0 } + [0, 0, 0]
        return ProcessInfo.processInfo.isOperatingSystemAtLeast(.init(majorVersion: n[0], minorVersion: n[1], patchVersion: n[2]))
    }

    nonisolated private static func newest() async -> Release? {
        let s = URLSession(configuration: .plain); defer { s.finishTasksAndInvalidate() }
        guard let (d, r) = try? await s.data(for: URLRequest(url: list)), (r as? HTTPURLResponse)?.statusCode == 200, d.count < 100_000 else { return nil }
        return read(d)
    }

    /// nil unless it is signed with our key and complete
    nonisolated static func read(_ d: Data) -> Release? {
        guard let s = d.range(of: Data("\nsignature ".utf8), options: .backwards),
              let sig = Data(base64Encoded: String(decoding: d[s.upperBound...], as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)),
              let signature = try? P256.Signing.ECDSASignature(derRepresentation: sig), let key = try? P256.Signing.PublicKey(x963Representation: key),
              key.isValidSignature(signature, for: d[...s.lowerBound]) else { return nil }
        var r = Release(); let lines = String(decoding: d[..<s.lowerBound], as: UTF8.self).components(separatedBy: "\n")
        guard lines.first == "tenlives-app 1" else { return nil }
        for l in lines.dropFirst() {
            if l.hasPrefix("- ") { r.notes.append(String(l.dropFirst(2))); continue }
            let w = l.split(separator: " ").map(String.init)
            if w.count == 2, w[0] == "version" { r.version = w[1] }
            if w.count == 2, w[0] == "macos" { r.macOS = w[1] }
            if w.count == 4, w[0] == "zip", let n = Int64(w[1]) { r.size = n; r.sha256 = w[2]; r.zip = URL(string: w[3]) }
        }
        return r.version.isEmpty || r.size <= 0 || r.zip == nil ? nil : r
    }

    // MARK: the popup's buttons

    private var work: Task<Void, Never>?, folder: URL?

    func later() { notNow = true; cancel() }
    func cancel() { work?.cancel(); work = nil; clock?.invalidate(); showing = false }

    /// The app is going: a half-finished download goes too, a finished one is the helper's.
    func quitting() { if let folder, state != .leaving { try? FileManager.default.removeItem(at: folder) }; folder = nil }

    func update() {
        guard let r = found, work == nil else { return }
        state = .working; pace = EvenPace(); ready = false; load = Download(); startClock(r.size)
        let load = load
        work = Task {
            do {
                let place = try Self.place()
                let f = try Self.onSameDisk(as: place); folder = f; defer { if Task.isCancelled { try? FileManager.default.removeItem(at: f) } }
                let new = try await Self.fetch(r, with: load, into: f)
                ready = true
                while !pace.full { try await Task.sleep(nanoseconds: 20_000_000) }          // the bar gets to its end
                try Task.checkCancellation()
                try Self.exchange(new, place)
                state = .leaving; clock?.invalidate()
                Self.reopen(place, deleting: f)
            } catch {
                guard !Task.isCancelled else { return }                 // (another one may be going already)
                quitting(); clock?.invalidate(); state = Self.failure(error)
            }
            work = nil
        }
    }

    // MARK: the bar: every percent as long as the others, like all bars here

    private var clock: Timer?, load = Download(), ready = false
    /// how much of the download the bar stands for, never more than is really there
    var shownBytes: Int64 { min(load.got, Int64(Double(found?.size ?? 0) * pace.shown)) }

    private func startClock(_ size: Int64) {
        clock?.invalidate()
        var last = ProcessInfo.processInfo.systemUptime, first: Double?, live = EvenPace(), written: [String: Int] = [:]
        let t = Timer(timeInterval: 1.0 / 60, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self else { return }
                let now = ProcessInfo.processInfo.systemUptime, got = self.load.got
                if got > 0, first == nil { first = now }
                var left: Double?
                if let f = first, now - f > 0.3 { left = Double(size - got) / (Double(got) / (now - f)) + 1 }         // a second for unpacking
                live.move(by: min(0.5, now - last), left: left, done: self.ready, spare: (0.05, 1)); last = now
                if BarDiary.file != nil { BarDiary.note("update", live, &written) }
                if live.percent != self.pace.percent || live.full != self.pace.full || abs(live.shown - self.pace.shown) > 0.0008 { self.pace = live }
            }
        }
        t.tolerance = 0.002; RunLoop.main.add(t, forMode: .common); clock = t
    }

    // MARK: the work

    enum Problem: Error { case damaged, place, notAllowed, disk(Int32) }

    private static func failure(_ e: Error) -> State {
        switch e {
        case Problem.damaged: return .failed("The download was damaged. Please try again.", settings: false)
        case Problem.place: return .failed("TenLives can’t replace itself in this folder. Move it to your Applications folder and open it again, or download the new version yourself.", settings: false)
        case Problem.notAllowed:
            if #available(macOS 13, *) { return .failed("macOS didn’t let TenLives replace itself. Turn on TenLives in Privacy & Security > App Management, then open TenLives again.", settings: true) }
            return failure(Problem.place)
        case Problem.disk(let n): return .failed("The new version couldn’t be put in place: \(String(cString: strerror(n))).", settings: false)
        case is URLError: return .failed("The download didn’t work. Check your internet connection and try again.", settings: false)
        default: return .failed("The update didn’t work: \(error(e))", settings: false)
        }
    }
    private static func error(_ e: Error) -> String { e.localizedDescription }

    /// Where the app really is. macOS opens an app that came from a browser in a read-only copy of its folder, until it is moved.
    nonisolated static func place() throws -> URL {
        var here = Bundle.main.bundleURL
        if here.path.contains("/AppTranslocation/") {
            typealias Original = @convention(c) (CFURL, UnsafeMutablePointer<Unmanaged<CFError>?>?) -> Unmanaged<CFURL>?
            guard let s = dlopen("/System/Library/Frameworks/Security.framework/Security", RTLD_LAZY), let f = dlsym(s, "SecTranslocateCreateOriginalPathForURL"),
                  let u = unsafeBitCast(f, to: Original.self)(here as CFURL, nil)?.takeRetainedValue() else { throw Problem.place }
            here = URL(fileURLWithPath: (u as URL).path)
        }
        let f = FileManager.default
        guard here.pathExtension == "app", f.isWritableFile(atPath: here.path), f.isWritableFile(atPath: here.deletingLastPathComponent().path) else { throw Problem.place }
        return here
    }

    nonisolated private static func onSameDisk(as place: URL) throws -> URL {
        do { return try FileManager.default.url(for: .itemReplacementDirectory, in: .userDomainMask, appropriateFor: place, create: true) } catch { throw Problem.place }
    }

    /// The new app, downloaded, checked, unpacked and ready to be put in place.
    nonisolated private static func fetch(_ r: Release, with load: Download, into folder: URL) async throws -> URL {
        let zip = folder.appendingPathComponent("TenLives.zip"), out = folder.appendingPathComponent("New")
        try await load.run(r.zip!, to: zip)
        guard let d = try? Data(contentsOf: zip, options: .alwaysMapped), Int64(d.count) == r.size, SHA256.hash(data: d).map({ String(format: "%02x", $0) }).joined() == r.sha256 else { throw Problem.damaged }
        let p = Process(); p.executableURL = URL(fileURLWithPath: "/usr/bin/ditto"); p.arguments = ["-x", "-k", zip.path, out.path]; p.standardError = FileHandle.nullDevice
        try p.run(); while p.isRunning { usleep(20_000) }
        try Task.checkCancellation()
        try? FileManager.default.removeItem(at: zip)
        let app = out.appendingPathComponent("TenLives.app"); var code: SecStaticCode?
        guard p.terminationStatus == 0, let b = Bundle(url: app), b.bundleIdentifier == Bundle.main.bundleIdentifier, b.infoDictionary?["CFBundleShortVersionString"] as? String == r.version,
              SecStaticCodeCreateWithPath(app as CFURL, [], &code) == errSecSuccess, let code, SecStaticCodeCheckValidity(code, SecCSFlags(rawValue: kSecCSCheckAllArchitectures), nil) == errSecSuccess else { throw Problem.damaged }
        // no “from the internet” mark, or macOS would ask about it again
        removexattr(app.path, "com.apple.quarantine", XATTR_NOFOLLOW)
        for n in (try? FileManager.default.subpathsOfDirectory(atPath: app.path)) ?? [] { removexattr(app.appendingPathComponent(n).path, "com.apple.quarantine", XATTR_NOFOLLOW) }
        try? FileManager.default.setAttributes([.modificationDate: Date()], ofItemAtPath: app.path)
        return app
    }

    /// Both apps change places in one step, so there is a whole TenLives in its folder at every moment.
    nonisolated private static func exchange(_ new: URL, _ place: URL) throws {
        func check(_ ok: Bool) throws { guard !ok else { return }; let n = errno; throw n == EPERM ? Problem.notAllowed : n == EACCES || n == EROFS ? Problem.place : Problem.disk(n) }
        if renamex_np(new.path, place.path, UInt32(RENAME_SWAP)) == 0 { return }
        guard errno == ENOTSUP || errno == EINVAL else { return try check(false) }
        let old = new.deletingLastPathComponent().appendingPathComponent("Old.app")             // a disk that can't do that
        try check(rename(place.path, old.path) == 0)
        if rename(new.path, place.path) != 0 { let n = errno; rename(old.path, place.path); errno = n; try check(false) }
    }

    /// Command-Q works with the popup open as well
    static func letQuit() { for w in NSApp.windows { w.preventsApplicationTerminationWhenModal = false } }

    /// A small helper waits until this app is gone, deletes the old version and opens the new one.
    private static func reopen(_ app: URL, deleting folder: URL) {
        let p = Process(); p.executableURL = URL(fileURLWithPath: "/bin/sh")
        p.arguments = ["-c", "n=0; while kill -0 $1 2>/dev/null; do n=$((n+1)); [ $n -gt 600 ] && exit 1; sleep 0.1; done; rm -rf \"$2\"; shift 2; exec /usr/bin/open \"$@\"", "sh", String(getpid()), folder.path]
            + (testList == nil ? [] : (ProcessInfo.processInfo.environment["TL_OPEN"] ?? "-g|-j").components(separatedBy: "|")) + [app.path]
        p.standardInput = FileHandle.nullDevice; p.standardOutput = FileHandle.nullDevice; p.standardError = FileHandle.nullDevice
        try? p.run()
        Self.letQuit()
        RunLoop.main.perform { NSApp.terminate(nil) }
    }

    /// One file, and how much of it has arrived.
    private final class Download: NSObject, URLSessionDownloadDelegate, @unchecked Sendable {
        private let lock = NSLock(); private var bytes: Int64 = 0, file: URL?, problem: Error?, end: CheckedContinuation<Void, Error>?
        var got: Int64 { lock.lock(); defer { lock.unlock() }; return bytes }

        func run(_ url: URL, to file: URL) async throws {
            let s = URLSession(configuration: .plain, delegate: self, delegateQueue: nil), t = s.downloadTask(with: url); defer { s.finishTasksAndInvalidate() }
            self.file = file
            try await withTaskCancellationHandler { try await withCheckedThrowingContinuation { end = $0; t.resume() } } onCancel: { t.cancel() }
        }
        func urlSession(_ s: URLSession, downloadTask: URLSessionDownloadTask, didWriteData n: Int64, totalBytesWritten all: Int64, totalBytesExpectedToWrite size: Int64) { lock.lock(); bytes = all; lock.unlock() }
        func urlSession(_ s: URLSession, downloadTask t: URLSessionDownloadTask, didFinishDownloadingTo temp: URL) {
            guard (t.response as? HTTPURLResponse)?.statusCode == 200 else { problem = URLError(.badServerResponse); return }
            do { try FileManager.default.moveItem(at: temp, to: file!) } catch { problem = error }
        }
        func urlSession(_ s: URLSession, task: URLSessionTask, didCompleteWithError e: Error?) {
            if let e = e ?? problem { end?.resume(throwing: e) } else { end?.resume() }; end = nil
        }
    }
}

private extension URLSessionConfiguration {
    /// nothing kept, nothing said about the Mac
    static var plain: URLSessionConfiguration {
        let c = ephemeral; c.httpAdditionalHeaders = ["User-Agent": "TenLives"]; c.timeoutIntervalForRequest = 30; c.requestCachePolicy = .reloadIgnoringLocalCacheData; return c
    }
}

/// The popup over the first screen.
struct UpdateView: View {
    @ObservedObject var updater: Updater

    private var new: String { updater.found?.version ?? "" }
    private func mb(_ n: Int64) -> String { String(format: "%.1f MB", Double(n) / 1e6) }

    var body: some View {
        VStack(spacing: 0) {
            Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 76, height: 76)
            Group {
                switch updater.state {
                case .offered: offer
                case .working, .leaving: progress
                case .failed(let why, let settings): failed(why, settings)
                }
            }
            .padding(.top, 12)
        }
        .padding(EdgeInsets(top: 24, leading: 28, bottom: 24, trailing: 28))
        .frame(width: 420)
        .onAppear { DispatchQueue.main.async { Updater.letQuit() } }
    }

    private var offer: some View {
        VStack(spacing: 0) {
            Text("TenLives \(new) Is Here").font(.title2.bold())
            Text("You have \(Updater.version).").ink(.secondary).padding(.top, 4)
            if let new = updater.found?.notes, !new.isEmpty {
                VStack(alignment: .leading, spacing: 8) {
                    ForEach(new, id: \.self) { n in
                        HStack(alignment: .firstTextBaseline, spacing: 8) { Text("•").ink(.secondary); Text(n).fixedSize(horizontal: false, vertical: true) }
                    }
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(14)
                .plate(Color.primary.opacity(0.05), in: RoundedRectangle(cornerRadius: 10, style: .continuous))
                .padding(.top, 18)
            } else { Text("This version fixes some bugs.").padding(.top, 16) }
            HStack(spacing: 12) {
                Button("Not Now") { updater.later() }.keyboardShortcut(.cancelAction).controlSize(.large)
                ProminentButton("Update") { updater.update() }
            }
            .padding(.top, 20)
        }
    }

    private var progress: some View {
        VStack(spacing: 0) {
            Text(updater.state == .leaving ? "Opening TenLives \(new)…" : "Downloading TenLives \(new)").font(.title2.bold())
            Bar(value: updater.pace.shown).padding(.top, 20)
            HStack {
                Text("\(mb(updater.shownBytes)) of \(mb(updater.found?.size ?? 0))")
                Spacer()
                Text("\(updater.pace.percent)%")
            }
            .steadyDigits().ink(.secondary).padding(.top, 8)
            Button("Cancel") { updater.cancel() }.keyboardShortcut(.cancelAction).controlSize(.large).disabled(updater.state == .leaving).padding(.top, 18)
        }
    }

    private func failed(_ why: String, _ settings: Bool) -> some View {
        VStack(spacing: 0) {
            Text("The Update Didn’t Work").font(.title2.bold())
            Text(why).ink(.secondary).multilineTextAlignment(.center).fixedSize(horizontal: false, vertical: true).padding(.top, 8)
            HStack(spacing: 12) {
                Button("Close") { updater.later() }.keyboardShortcut(.cancelAction).controlSize(.large)
                Button("Download Page") { NSWorkspace.shared.open(Updater.downloadPage) }.controlSize(.large)
                if settings { ProminentButton("Open Settings") { NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_AppBundles")!) } }
                else { ProminentButton("Try Again") { updater.update() } }
            }
            .padding(.top, 20)
        }
    }
}
