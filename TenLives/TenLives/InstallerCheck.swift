import Foundation

/// Checks a chosen installer image, read-only, one step at a time, so the ring on the screen can fill.
@MainActor
final class InstallerCheck: ObservableObject {
    enum State: Equatable { case waiting, running, passed, failed(String) }

    struct Step: Identifiable {
        let id: Int
        let title: String           // what is being tested, under the ring
        var detail = ""             // what was found
        var state: State = .waiting
    }

    @Published var steps: [Step] = [
        "Opening the disc image",
        "Finding Mac OS X on it",
        "Reading its version",
        "Testing the startup files",
        "Testing the Installer",
        "Testing the essential software",
        "Testing the BSD software",
        "Testing the package list",
        "Ejecting the disc image",
    ].enumerated().map { Step(id: $0.offset, title: $0.element) }

    var completed: Int { steps.filter { $0.state == .passed }.count }

    @Published var version: String?      // "10.0.3"
    @Published var build: String?        // "4P13"
    @Published var finished = false

    var current: Step? { steps.first { $0.state == .running } }
    var failure: String? {
        for s in steps { if case .failed(let why) = s.state { return why } }
        return nil
    }
    var passed: Bool { finished && steps.allSatisfy { $0.state == .passed } }

    /// The one Cheetah version this release supports (10.0.3).
    nonisolated static let supportedMinor = 3

    /// the image that is open right now, so quitting in the middle doesn't leave it mounted
    nonisolated(unsafe) private static var opened: String?
    static func ejectOpened() { if let d = opened { detach(d) } }

    let image: URL
    init(image: URL) { self.image = image }

    private var started = false
    func run() async {
        guard !started else { return }
        started = true
        var device: String?
        var volume: URL?
        defer { if let device { Self.detach(device) } }

        // 1. attach read-only, no Finder window, no verification pass
        guard await step(0, { () -> Result<(String, [String]), CheckError> in
            Self.attach(self.image)
        }, keep: { device = $0.0; self.steps[0].detail = "Opened read-only" }) else { return finish() }

        // 2. the volume that holds a Mac OS X system
        let mounts = await Task.detached { Self.mountPoints(of: device!) }.value
        guard await step(1, { () -> Result<URL, CheckError> in
            for m in mounts {
                let url = URL(fileURLWithPath: m)
                if FileManager.default.fileExists(atPath: url.appendingPathComponent("System/Library/CoreServices/SystemVersion.plist").path) {
                    return .success(url)
                }
            }
            return .failure(.init("No Mac OS X system on this image"))
        }, keep: { volume = $0; self.steps[1].detail = (try? $0.resourceValues(forKeys: [.volumeNameKey]))?.volumeName ?? $0.lastPathComponent }) else { return finish() }
        let root = volume!

        // 3. the version. TenLives 1.0 is built and tested against Mac OS X 10.0.3 only: its translated programs
        //    and patches match those exact files. Other 10.0.x discs come with the 10.0.4 update support (later).
        guard await step(2, { () -> Result<(String, String), CheckError> in
            guard let d = NSDictionary(contentsOf: root.appendingPathComponent("System/Library/CoreServices/SystemVersion.plist")),
                  let v = d["ProductVersion"] as? String else { return .failure(.init("Its version could not be read")) }
            let b = d["ProductBuildVersion"] as? String ?? ""
            let parts = v.split(separator: ".").compactMap { Int($0) }
            let minor = parts.count > 2 ? parts[2] : 0
            guard parts.count >= 2, parts[0] == 10, parts[1] == 0 else {
                return .failure(.init("This is Mac OS X \(v), not Mac OS X 10.0 Cheetah"))
            }
            guard minor == Self.supportedMinor else {
                return .failure(.init("This is a Mac OS X \(v) disc. TenLives 1.0 needs a 10.0.3 disc; "
                                      + "every 10.0 disc will work in a later update"))
            }
            return .success((v, b))
        }, keep: { self.version = $0.0; self.build = $0.1; self.steps[2].detail = $0.1.isEmpty ? $0.0 : "\($0.0) (\($0.1))" }) else { return finish() }

        // 4-8. the files a Cheetah install needs
        let need: [(Int, [String], String, String)] = [
            (3, ["mach_kernel", "System/Library/CoreServices/BootX"], "mach_kernel · BootX", "The kernel or BootX is missing"),
            (4, ["Applications/Utilities/Installer.app"], "Installer.app", "Installer.app is missing"),
            (5, ["System/Installation/Packages/Essentials.pkg"], "Essentials.pkg", "Essentials.pkg is missing"),
            (6, ["System/Installation/Packages/BSD.pkg"], "BSD.pkg", "BSD.pkg is missing"),
            (7, ["System/Installation/Packages/OSInstall.mpkg"], "OSInstall.mpkg", "OSInstall.mpkg is missing"),
        ]
        for (i, paths, found, message) in need {
            guard await step(i, { () -> Result<Void, CheckError> in
                paths.allSatisfy { FileManager.default.fileExists(atPath: root.appendingPathComponent($0).path) }
                    ? .success(()) : .failure(.init(message))
            }, keep: { _ in self.steps[i].detail = found }) else { return finish() }
        }

        // 9. eject
        let dev = device!
        device = nil
        _ = await step(8, { () -> Result<Void, CheckError> in
            Self.detach(dev) ? .success(()) : .failure(.init("The image could not be ejected"))
        }, keep: { _ in self.steps[8].detail = "Nothing left mounted" })
        finish()
    }

    private func finish() { finished = true }

    /// Runs one check off the main thread with a short pause so each name can be read; marks it passed or failed.
    private func step<T>(_ i: Int, _ work: @escaping @Sendable () -> Result<T, CheckError>,
                         keep: (T) -> Void) async -> Bool {
        steps[i].state = .running
        let started = Date()
        let result = await Task.detached(operation: work).value
        let elapsed = Date().timeIntervalSince(started)
        if elapsed < 0.45 { await rest(0.45 - elapsed) }
        switch result {
        case .success(let value): keep(value); steps[i].state = .passed; return true
        case .failure(let e): steps[i].state = .failed(e.message); return false
        }
    }

    struct CheckError: Error { let message: String; init(_ m: String) { message = m } }

    // MARK: - hdiutil

    nonisolated private static func hdiutil(_ args: [String]) -> (Int32, Data) {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/hdiutil")
        p.arguments = args
        let out = Pipe()
        p.standardOutput = out
        p.standardError = FileHandle.nullDevice
        do { try p.run() } catch { return (-1, Data()) }
        let data = out.fileHandleForReading.readDataToEndOfFile()
        p.waitUntilExit()
        return (p.terminationStatus, data)
    }

    /// Attach read-only; returns the whole-disk device and the mount points.
    nonisolated private static func attach(_ image: URL) -> Result<(String, [String]), CheckError> {
        let (status, data) = hdiutil(["attach", "-readonly", "-nobrowse", "-noverify", "-noautofsck", "-plist", image.path])
        guard status == 0,
              let pl = try? PropertyListSerialization.propertyList(from: data, format: nil) as? [String: Any],
              let ents = pl["system-entities"] as? [[String: Any]] else {
            return .failure(.init("This file can't be opened as a disc image"))
        }
        let devs = ents.compactMap { $0["dev-entry"] as? String }
        guard let whole = devs.min(by: { $0.count < $1.count }) else { return .failure(.init("No disk in this image")) }
        opened = whole
        return .success((whole, ents.compactMap { $0["mount-point"] as? String }))
    }

    nonisolated private static func mountPoints(of device: String) -> [String] {
        let (_, data) = hdiutil(["info", "-plist"])
        guard let pl = try? PropertyListSerialization.propertyList(from: data, format: nil) as? [String: Any],
              let images = pl["images"] as? [[String: Any]] else { return [] }
        for img in images {
            let ents = img["system-entities"] as? [[String: Any]] ?? []
            if ents.contains(where: { ($0["dev-entry"] as? String) == device }) {
                return ents.compactMap { $0["mount-point"] as? String }
            }
        }
        return []
    }

    @discardableResult
    nonisolated private static func detach(_ device: String) -> Bool {
        // read-only, so nothing to flush: force it rather than wait for Spotlight to let go of the volume
        guard hdiutil(["detach", device, "-force", "-quiet"]).0 == 0 else { return false }
        if opened == device { opened = nil }
        return true
    }
}
