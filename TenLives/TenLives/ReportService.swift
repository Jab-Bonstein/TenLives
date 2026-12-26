import Foundation

/// Sends a tester's issue report to the TenLives reports relay (TenLivesReports/worker.js, a Cloudflare Worker), which
/// emails it on. The destination address lives only in the Worker's secrets; the app knows nothing but the relay URL.
enum ReportService {
    /// The relay (TenLivesReports, put online by its setup.sh on Dec 26 2026). Override for testing:
    /// `defaults write com.jab.TenLives ReportEndpoint http://127.0.0.1:18991/report`
    static let defaultEndpoint = "https://tenlives-reports.loyal-browser-updates.workers.dev/report"
    static let appKey = "tl-reports-v1"		// not a secret: keeps stray bots out (the relay also rate-limits)

    static var endpoint: URL? {
        let s = UserDefaults.standard.string(forKey: "ReportEndpoint") ?? defaultEndpoint
        return s.contains("REPLACE-ME") ? nil : URL(string: s)
    }

    struct Attachment: Identifiable, Hashable {
        let id = UUID()
        let url: URL
        let size: Int
        var name: String { url.lastPathComponent }
    }
    static let maxAttachmentBytes = 8 * 1024 * 1024		// all files together (the relay allows a bit more)

    struct Report {
        var machine = "", modelID = "", cheetah = "10.0.3", category = "", title = "", description = "", steps = "", contact = ""
        var includeDrive = true
        var attachments: [Attachment] = []
    }

    enum SendError: LocalizedError {
        case notConfigured, tooLarge, server(String)
        var errorDescription: String? {
            switch self {
            case .notConfigured: return "Reporting isn't set up in this build of TenLives yet."
            case .tooLarge: return "The attachments are too big (8 MB at most in total)."
            case .server(let s): return s
            }
        }
    }

    /// Sends the report; returns its ID (e.g. TL-20261221-4F2A).
    static func send(_ r: Report) async throws -> String {
        guard let url = endpoint else { throw SendError.notConfigured }
        guard r.attachments.reduce(0, { $0 + $1.size }) <= maxAttachmentBytes else { throw SendError.tooLarge }
        var files: [[String: String]] = []
        for a in r.attachments {
            let data = try Data(contentsOf: a.url)
            files.append(["name": a.name, "data": data.base64EncodedString()])
        }
        let body: [String: Any] = [
            "machine": r.machine, "model_id": r.modelID, "cheetah": r.cheetah, "category": r.category,
            "title": r.title, "description": r.description, "steps": r.steps, "contact": r.contact,
            "app_version": appVersion, "host": hostDescription, "drive": r.includeDrive ? (driveSummary() ?? "") : "",
            "website": "", "attachments": files,
        ]
        var req = URLRequest(url: url, timeoutInterval: 60)
        req.httpMethod = "POST"
        req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        req.setValue(appKey, forHTTPHeaderField: "X-TenLives-Key")
        req.httpBody = try JSONSerialization.data(withJSONObject: body)
        let (data, resp) = try await URLSession.shared.data(for: req)
        let reply = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any]
        if (resp as? HTTPURLResponse)?.statusCode == 200, reply?["ok"] as? Bool == true, let id = reply?["id"] as? String {
            return id
        }
        throw SendError.server(reply?["error"] as? String ?? "The report could not be sent. Check your internet connection.")
    }

    // MARK: details added automatically

    static var appVersion: String {
        let i = Bundle.main.infoDictionary
        return "\(i?["CFBundleShortVersionString"] as? String ?? "?") (\(i?["CFBundleVersion"] as? String ?? "?"))"
    }

    /// The Mac running the TenLives app (not necessarily the one with the problem).
    static var hostDescription: String {
        var size = 0
        sysctlbyname("hw.model", nil, &size, nil, 0)
        var model = [CChar](repeating: 0, count: max(size, 1))
        sysctlbyname("hw.model", &model, &size, nil, 0)
        let v = ProcessInfo.processInfo.operatingSystemVersion
        return "\(String(cString: model)), macOS \(v.majorVersion).\(v.minorVersion).\(v.patchVersion)"
    }

    /// What's on a connected TenLives drive (no admin rights needed: only the EFI partition and world-readable files).
    static func driveSummary() -> String? {
        let fm = FileManager.default
        var out: [String] = []
        func read(_ p: String, _ label: String, limit: Int = 1500) {
            guard let d = fm.contents(atPath: p),
                  let s = String(data: d, encoding: .utf8) ?? String(data: d, encoding: .isoLatin1) else { return }
            out.append("\(label):\n" + String(s.prefix(limit)).trimmingCharacters(in: .whitespacesAndNewlines))
        }
        let efi = "/Volumes/CHEETAHEFI/cheetah"
        if fm.fileExists(atPath: efi) {
            read("\(efi)/VERSION", "EFI VERSION")
            read("\(efi)/boot.txt", "boot.txt")
            if let k = try? fm.attributesOfItem(atPath: "\(efi)/mach_kernel"), let n = k[.size] as? Int,
               let d = k[.modificationDate] as? Date {
                out.append("EFI mach_kernel: \(n) bytes, \(DateFormatter.localizedString(from: d, dateStyle: .medium, timeStyle: .short))")
            }
        }
        // (the disk can have any name)
        for v in (try? fm.contentsOfDirectory(atPath: "/Volumes")) ?? [] where fm.fileExists(atPath: "/Volumes/\(v)/Library/TenLives/version") {
            read("/Volumes/\(v)/Library/TenLives/version", "Installed TenLives version")
            read("/Volumes/\(v)/System/Library/CoreServices/SystemVersion.plist", "SystemVersion.plist", limit: 800)
            break
        }
        return out.isEmpty ? nil : out.joined(separator: "\n\n")
    }
}
