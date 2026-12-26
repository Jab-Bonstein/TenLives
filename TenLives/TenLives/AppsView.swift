import AppKit
import SwiftUI
import UniformTypeIdentifiers

/// Optional: apps to put on the new system. Drop in anything old Mac apps come in; each one is unpacked and checked against Mac OS X 10.0.
struct AppsView: View {
    @ObservedObject var shelf: AppShelf
    let room: Int64
    var onBack: () -> Void
    var onContinue: () -> Void
    @State private var targeted = false

    private var leftOut: Set<UUID> { shelf.leftOut(room: room) }
    private var badCount: Int {
        shelf.items.filter { if case .bad = $0.state { return true }; return leftOut.contains($0.id) }.count
    }
    private var goodCount: Int { shelf.items.filter { $0.state == .good && !leftOut.contains($0.id) }.count }

    var body: some View {
        VStack(spacing: 0) {
            StepHeader(title: "Add Your Apps", text: "Optional. Every app is checked for Mac OS X 10.0 before it goes on your disk.")
                .padding(.top, 26)
            Label("You can add any PowerPC app for Mac OS X. TenLives translates it to Intel in the build step.", systemImage: "info.circle")
                .font(.callout)
                .ink(.secondary)
                .padding(.top, 8)

            Group {
                if shelf.items.isEmpty { emptyZone } else { list }
            }
            .frame(width: 720, height: 322)
            .plate(targeted ? Color.accentColor.opacity(0.08) : Color.primary.opacity(0.03), in: RoundedRectangle(cornerRadius: 18, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 18, style: .continuous)
                .strokeBorder(targeted ? Color.accentColor : Color.primary.opacity(0.18), style: StrokeStyle(lineWidth: 1.5, dash: [7, 5])))
            .animation(.soft(0.2), value: targeted)
            .padding(.top, 14)

            RoomBar(used: shelf.used(room: room), room: room, count: shelf.items.count - badCount)
                .frame(width: 720)
                .padding(.top, 12)

            Text(message)
                .font(.callout)
                .ink(shelf.refused != nil || badCount > 0 ? .red : .secondary)
                .lineLimit(1)
                .padding(.top, 8)

            Spacer(minLength: 0)

            HStack(spacing: 12) {
                BackButton(action: onBack).disabled(shelf.staging)
                if !shelf.items.isEmpty { Button("Add More…", action: choose).controlSize(.large).disabled(shelf.staging) }
                mainButton
            }
            .padding(.bottom, 24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .contentShape(Rectangle())
        .dropsFiles($targeted) { files in
            guard !files.isEmpty, !shelf.staging else { return false }
            shelf.add(files, room: room)
            return true
        }
        .animation(.soft(0.25), value: shelf.items)
    }

    @ViewBuilder private var mainButton: some View {
        if shelf.staging {
            ProminentButton("Adding…") {}.disabled(true)
        } else if shelf.checking {
            ProminentButton("Verifying…") {}.disabled(true)
        } else if shelf.unchecked > 0 {
            ProminentButton("Verify Apps") { shelf.verify(room: room) }.disabled(shelf.measuring)
        } else {
            ProminentButton(shelf.items.isEmpty ? "Skip" : "Continue") {
                Task { if await shelf.stage(room: room) { onContinue() } }
            }
            .disabled(shelf.measuring)
        }
    }

    private var message: String {
        if let r = shelf.refused { return r }
        if shelf.items.isEmpty || shelf.checking { return " " }
        let twice = shelf.twiceText.map { " " + $0 } ?? ""
        if badCount > 0 { return (badCount == 1 ? "The app with a red mark will not be added." : "The \(badCount) apps with a red mark will not be added.") + twice }
        if shelf.unchecked > 0 { return " " }
        return (goodCount == 1 ? "This app will be on your disk." : "All \(goodCount) apps will be on your disk.") + twice
    }

    private var emptyZone: some View {
        VStack(spacing: 12) {
            Image(systemName: "square.and.arrow.down.on.square")
                .font(.system(size: 40))
                .ink(targeted ? .color(.accentColor) : .secondary)
                .bounces(on: targeted)
            Text("Drop apps here")
                .font(.title3.weight(.semibold))
            Text("Any format: .app, .dmg, .smi, .img, .bin, .hqx, .sit, .zip, .7z, .pkg, installers, whole folders")
                .font(.callout)
                .ink(.secondary)
            Button("Choose…", action: choose).controlSize(.large).padding(.top, 4)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    private var list: some View {
        ScrollView {
            LazyVStack(spacing: 10) {
                ForEach(shelf.items) { i in
                    AppRow(item: i, fits: !leftOut.contains(i.id)) { shelf.remove(i.id) }
                }
            }
            .padding(14)
        }
    }

    private func choose() {
        let p = NSOpenPanel()
        p.allowsMultipleSelection = true
        p.canChooseDirectories = true
        p.canChooseFiles = true
        p.message = "Choose apps for Mac OS X 10.0, in any format"
        p.prompt = "Add"
        if p.runModal() == .OK { shelf.add(p.urls, room: room) }
    }
}

/// How much of the disk's free room the apps take.
private struct RoomBar: View {
    let used: Int64, room: Int64
    let count: Int

    private func text(_ b: Int64) -> String { ByteCountFormatter.string(fromByteCount: b, countStyle: .file) }

    var body: some View {
        VStack(spacing: 5) {
            GeometryReader { g in
                let part = room > 0 ? min(1, Double(used) / Double(room)) : 0
                ZStack(alignment: .leading) {
                    Capsule().fill(Color.primary.opacity(0.08))
                    Capsule().fill(part > 0.9 ? Color.orange : Color.accentColor).frame(width: used > 0 ? max(7, g.size.width * part) : 0)
                }
            }
            .frame(height: 7)
            HStack {
                Text(count == 0 ? "No apps yet" : count == 1 ? "1 app, \(text(used))" : "\(count) apps, \(text(used))")
                Spacer()
                Text("Room for \(text(max(0, room - used))) more")
            }
            .font(.system(size: 12)).ink(.secondary).steadyDigits()
        }
    }
}

/// One app in the list: its icon, its name and how it is doing. Outlined and tinted green with a checkmark when it is good, red with an X when it isn't.
private struct AppRow: View {
    let item: AppShelf.Item
    let fits: Bool
    var onRemove: () -> Void
    @State private var hovering = false
    @State private var showing = false

    private var tint: Color? {
        switch item.state {
        case .good: return fits ? .green : .red
        case .bad: return .red
        default: return nil
        }
    }

    private var line: String {
        switch item.state {
        case .waiting: return ByteCountFormatter.string(fromByteCount: item.bytes, countStyle: .file) + " · not checked yet"
        case .good where fits && item.from != nil: return "Good for Mac OS X 10.0 · from " + item.from!
        case .checking(let now): return now
        case .good: return fits ? "Good for Mac OS X 10.0" : "There isn’t enough room left on the disk for it"
        case .bad(let why): return why
        }
    }

    var body: some View {
        HStack(spacing: 14) {
            Image(nsImage: item.icon ?? NSWorkspace.shared.icon(forFile: item.url.path)).resizable().frame(width: 42, height: 42)
            VStack(alignment: .leading, spacing: 2) {
                Text(item.name).font(.system(size: 14, weight: .semibold)).lineLimit(1).truncationMode(.middle)
                Text(line)
                    .font(.system(size: 11.5))
                    .ink(tint == .red ? .red : .secondary)
                    .lineLimit(1)
                    .fadingText()
            }
            Spacer(minLength: 4)
            mark
        }
        .padding(.horizontal, 16)
        .frame(height: 66)
        .plate((tint ?? .clear).opacity(0.12), in: RoundedRectangle(cornerRadius: 14, style: .continuous))
        .plate(Color(NSColor.controlBackgroundColor), in: RoundedRectangle(cornerRadius: 14, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 14, style: .continuous)
            .strokeBorder(tint ?? Color.primary.opacity(0.1), lineWidth: tint == nil ? 1 : 2))
        .over(.topLeading) {
            if hovering {
                Button(action: onRemove) {
                    Image(systemName: "xmark.circle.fill").font(.system(size: 18)).ink(mark: .white, on: .gray)
                }
                .buttonStyle(.plain)
                .help("Remove from the list")
                .accessibilityLabel("Remove \(item.name)")
                .offset(x: -7, y: -7)
            }
        }
        .contentShape(Rectangle())
        .onHover { hovering = $0 }
        .onTapGesture { if item.report != nil { showing = true } }
        .help(item.report == nil ? item.url.lastPathComponent : line)
        .popover(isPresented: $showing) { if let r = item.report { ReportCard(name: item.name, report: r) } }
        .animation(.soft(0.3), value: item.state)
    }

    @ViewBuilder private var mark: some View {
        switch item.state {
        case .waiting: EmptyView()
        case .checking: ProgressView().controlSize(.small)
        case .good where fits: Image(systemName: "checkmark.circle.fill").font(.system(size: 24)).ink(mark: .white, on: .green)
        default: Image(systemName: "xmark.circle.fill").font(.system(size: 24)).ink(mark: .white, on: .red)
        }
    }
}

/// Everything the checker looked at.
struct ReportCard: View {
    let name: String
    let report: AppShelf.Report

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(name).font(.headline)
            ForEach(report.checks) { c in
                HStack(alignment: .firstTextBaseline, spacing: 8) {
                    Image(systemName: c.ok ? "checkmark.circle.fill" : "xmark.circle.fill").ink(mark: .white, on: c.ok ? .green : .red)
                    VStack(alignment: .leading, spacing: 1) {
                        Text(c.title).font(.system(size: 12, weight: .semibold))
                        Text(c.detail).font(.system(size: 11.5)).ink(.secondary).fixedSize(horizontal: false, vertical: true)
                    }
                }
            }
            ForEach(report.notes, id: \.self) { n in
                Label(n, systemImage: "info.circle").font(.system(size: 11.5)).ink(.secondary).fixedSize(horizontal: false, vertical: true)
            }
        }
        .padding(16)
        .frame(width: 340, alignment: .leading)
    }
}
