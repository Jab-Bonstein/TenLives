import SwiftUI
import UniformTypeIdentifiers

/// "Report an Issue" (Help menu, and the last page): testers describe a problem with TenLives on their
/// Mac and send it. It goes to the TenLives reports relay, which emails it on (ReportService).
@MainActor enum ReportWindow {
    private static var window: NSWindow?
    static var isOpen: Bool { window?.isVisible ?? false }
    static func show() {
        if window == nil {
            let w = NSWindow(contentViewController: NSHostingController(rootView: ReportView()))
            w.title = "Report an Issue"; w.styleMask = [.titled, .closable, .miniaturizable]; w.isReleasedWhenClosed = false; w.center(); window = w
        }
        window?.makeKeyAndOrderFront(nil)
    }
    static func close() { window?.close(); window = nil }
}

struct ReportView: View {
    @State private var report = ReportService.Report()
    @State private var mac = MacChoice()
    @State private var choosingFiles = false
    @State private var sending = false
    @State private var sentID: String?
    @State private var error: String?

    static let areas = ["Installing", "Starting up", "Logging in", "Wi-Fi / internet", "Internet Explorer",
                        "Sound", "Display / graphics", "Trackpad / mouse", "Keyboard / function keys", "Battery / sleep",
                        "USB / disks", "An app", "Something else"]
    static let appAreas = ["Checking the Mac OS X disc", "Choosing the disk", "Adding apps", "Creating the disk", "Something else"]

    private var ready: Bool { mac.name != nil }             // which Mac it is about is clear, so the rest can be answered
    private var canSend: Bool {
        ready && !report.category.isEmpty && !report.description.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty && !sending
    }
    private var attachedBytes: Int { report.attachments.reduce(0) { $0 + $1.size } }

    var body: some View {
        Group {
            if let id = sentID { sent(id) } else { form }
        }
        .frame(width: 560, height: 640)
        .changed(mac.isApp) { _ in report.category = "" }
        .onReceive(NotificationCenter.default.publisher(for: .init("tl-report"))) { n in          // (tests)
            if n.object as? String == "send" { report.category = Self.areas[3]; report.title = "Test report"; report.description = "This is a test from TenLives. Nothing is wrong."; Task { await send() }; return }
            let a = (n.object as? String ?? "").components(separatedBy: "/"); mac = MacChoice()
            if a.count > 0 { mac.kind = a[0] }; if a.count > 1 { mac.size = a[1] }; if a.count > 2 { mac.screen = a[2] }; if a.count > 3 { mac.year = a[3] }
        }
    }

    /// "Choose…" until something is chosen
    private func pick(_ title: String, _ value: Binding<String?>, _ all: [String]) -> some View {
        MenuRow(title: title) {
            Picker(title, selection: value) {
                if value.wrappedValue == nil { Text("Choose…").tag(String?.none) }
                ForEach(all, id: \.self) { Text($0).tag(String?.some($0)) }
            }
        }
    }

    private var form: some View {
        VStack(spacing: 0) {
            FormBox {
                Section {
                    Text("Something not working in TenLives? Tell us what happened and we'll look into it.")
                        .ink(.secondary)
                }
                Section {
                    MenuRow(title: "Mac") {
                        Picker("Mac", selection: $mac.kind) {
                            if mac.kind == nil { Text("Choose…").tag(String?.none) }
                            ForEach(MacList.kinds, id: \.self) { Text($0).tag(String?.some($0)) }
                            Divider()
                            Text(MacList.other).tag(String?.some(MacList.other))
                            Text(MacList.app).tag(String?.some(MacList.app))
                        }
                    }
                    if mac.isOther { Field("Which Mac?", $mac.typed, "e.g. a PC with Mac OS X") }
                    if !mac.sizes.isEmpty { pick("Size", $mac.size, mac.sizes) }
                    if !mac.screens.isEmpty { pick("Display", $mac.screen, mac.screens) }
                    if !mac.models.isEmpty { pick("Year", $mac.year, mac.models.map(\.year)) }
                } header: {
                    GroupHead("Which Mac has the problem?")
                } footer: {
                    if let m = mac.model { GroupFoot(m.id).selectable() }
                    else if mac.kind == nil { GroupFoot("The Intel Mac you start Mac OS X on. Its size and year come next.") }
                }
                Section(header: GroupHead("The problem")) {
                    pick("Area", Binding(get: { report.category.isEmpty ? nil : report.category }, set: { report.category = $0 ?? "" }), mac.isApp ? Self.appAreas : Self.areas)
                    Field("Summary", $report.title, "e.g. Wi-Fi connects but pages don't load")
                    VStack(alignment: .leading, spacing: 6) {
                        Text("What happened?")
                        TextEditor(text: $report.description)
                            .font(.body)
                            .frame(minHeight: 110)
                            .editorPlate()
                    }
                    VStack(alignment: .leading, spacing: 6) {
                        Text("Steps to make it happen again").ink(.secondary)
                        TextEditor(text: $report.steps)
                            .font(.body)
                            .frame(minHeight: 60)
                            .editorPlate()
                    }
                }
                .disabled(!ready)
                Section {
                    ForEach(report.attachments) { a in
                        HStack {
                            Image(systemName: "doc")
                            Text(a.name).lineLimit(1).truncationMode(.middle)
                            Spacer()
                            Text(ByteCountFormatter.string(fromByteCount: Int64(a.size), countStyle: .file)).ink(.secondary)
                            Button { report.attachments.removeAll { $0.id == a.id } } label: { Image(systemName: "xmark.circle.fill") }
                                .buttonStyle(.borderless)
                                .ink(.secondary)
                        }
                    }
                    Button("Add Screenshots or Files…") { choosingFiles = true }
                    if attachedBytes > ReportService.maxAttachmentBytes {
                        Text("That's more than 8 MB. Remove something or use smaller screenshots.").ink(.red)
                    }
                } header: {
                    GroupHead("Attachments")
                } footer: {
                    GroupFoot("Photos of the screen help a lot. Up to 8 MB in total.")
                }
                .disabled(!ready)
                Section {
                    Field("Your email", $report.contact, "Optional, if you'd like a reply")
                    Toggle("Include details from a connected TenLives drive", isOn: $report.includeDrive)
                } footer: {
                    GroupFoot("Also sent: the TenLives version and this Mac's model and macOS version.")
                }
                .disabled(!ready)
            }

            Divider()
            HStack {
                if let error {
                    Label(error, systemImage: "exclamationmark.triangle.fill")
                        .ink(.red)
                        .lineLimit(2)
                }
                Spacer()
                Button("Cancel") { ReportWindow.close() }
                    .keyboardShortcut(.cancelAction)
                Button {
                    Task { await send() }
                } label: {
                    if sending { ProgressView().controlSize(.small).padding(.horizontal, 10) } else { Text("Send Report") }
                }
                .keyboardShortcut(.defaultAction)
                .disabled(!canSend || attachedBytes > ReportService.maxAttachmentBytes)
            }
            .padding(16)
        }
        .fileImporter(isPresented: $choosingFiles, allowedContentTypes: [.image, .movie, .plainText, .log, .pdf, .data],
                      allowsMultipleSelection: true) { result in
            guard case .success(let urls) = result else { return }
            for u in urls {
                let size = (try? u.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
                if !report.attachments.contains(where: { $0.url == u }) { report.attachments.append(.init(url: u, size: size)) }
            }
        }
    }

    private func sent(_ id: String) -> some View {
        VStack(spacing: 14) {
            Image(systemName: "checkmark.circle.fill")
                .font(.system(size: 56))
                .ink(.green)
            Text("Report sent").font(.title2.weight(.semibold))
            Text("Thanks for helping make TenLives better. Your report number is \(id).")
                .multilineTextAlignment(.center)
                .ink(.secondary)
                .selectable()
            HStack {
                Button("Send Another") {
                    report = ReportService.Report(); mac = MacChoice()
                    sentID = nil
                }
                Button("Done") { ReportWindow.close() }.keyboardShortcut(.defaultAction)
            }
            .padding(.top, 8)
        }
        .padding(40)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    private func send() async {
        error = nil
        sending = true
        defer { sending = false }
        var r = report
        r.machine = mac.name ?? ""; r.modelID = mac.model?.id ?? ""
        do {
            sentID = try await ReportService.send(r)
        } catch {
            self.error = error.localizedDescription
        }
    }
}

#Preview {
    ReportView()
}
