import SwiftUI

/// Which kind of disk to make: only the installer, or also a Macintosh HD to run Cheetah from.
struct DiskTypeView: View {
    @Binding var kind: DiskKind?
    var onBack: () -> Void
    var onContinue: () -> Void

    var body: some View {
        VStack(spacing: 0) {
            StepHeader(title: "Choose Your Disk Type", text: "What should TenLives make?")
                .padding(.top, 40)
            HStack(spacing: 28) {
                ForEach(DiskKind.allCases) { k in
                    DiskTypeCard(kind: k, chosen: kind == k) { kind = k }
                }
            }
            .padding(.top, 26)
            Spacer(minLength: 0)
            HStack(spacing: 12) {
                BackButton(action: onBack)
                ProminentButton("Continue", action: onContinue).disabled(kind == nil)
            }
            .padding(.bottom, 24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

private struct DiskTypeCard: View {
    let kind: DiskKind
    let chosen: Bool
    var action: () -> Void
    @State private var hovering = false

    var body: some View {
        Button(action: action) {
            VStack(spacing: 0) {
                Image(systemName: kind.symbol)
                    .font(.system(size: 84, weight: .regular))
                    .ink(chosen ? .tint : .primary)
                    .frame(height: 104)
                    .padding(.top, 36)
                Text(kind.title)
                    .font(.title3.bold())
                    .padding(.top, 18)
                Text(kind.summary)
                    .font(.callout)
                    .ink(.secondary)
                    .multilineTextAlignment(.center)
                    .fixedSize(horizontal: false, vertical: true)
                    .padding(.top, 8)
                Spacer(minLength: 0)
                Text(kind.need)
                    .font(.callout.weight(.semibold))
                    .padding(.bottom, 20)
            }
            .padding(.horizontal, 20)
            .frame(width: 250, height: 336)
            .plate(chosen ? Color.accentColor.opacity(0.07) : Color(NSColor.controlBackgroundColor),
                        in: RoundedRectangle(cornerRadius: 20, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 20, style: .continuous)
                .strokeBorder(chosen ? Color.accentColor : Color.primary.opacity(hovering ? 0.25 : 0.12), lineWidth: chosen ? 3 : 1))
            .shadow(color: .black.opacity(hovering || chosen ? 0.12 : 0.05), radius: hovering || chosen ? 12 : 5, y: 3)
            .contentShape(RoundedRectangle(cornerRadius: 20, style: .continuous))
        }
        .buttonStyle(.plain)
        .onHover { hovering = $0 }
        .animation(.soft(0.2), value: hovering)
        .animation(.soft(0.2), value: chosen)
        .accessibilityAddTraits(chosen ? .isSelected : [])
    }
}

/// Which external disk. Nothing is written yet; plugging one in or out shows up by itself.
struct DiskPickerView: View {
    let kind: DiskKind
    @Binding var disk: ExternalDisk?
    var onBack: () -> Void
    var onContinue: () -> Void
    @State private var disks: [ExternalDisk]?
    @State private var refreshing = false
    @State private var turns = 0.0

    var body: some View {
        VStack(spacing: 0) {
            StepHeader(title: "Choose Your Disk", text: "Any format works. Nothing is erased now, and TenLives asks again before it writes.")
                .padding(.top, 40)

            ScrollView {
                VStack(spacing: 10) {
                    ForEach(disks ?? []) { d in
                        DiskRow(disk: d, kind: kind, chosen: disk == d) { disk = d }
                    }
                }
                .padding(4)
            }
            .over {
                if disks == nil {
                    ProgressView()
                } else if disks!.isEmpty {
                    VStack(spacing: 10) {
                        Image(systemName: "externaldrive").font(.system(size: 44)).ink(.secondary)
                        Text("No external disk is connected").font(.headline)
                        Text("Plug in a USB stick or drive. It shows up here by itself.").font(.callout).ink(.secondary)
                    }
                }
            }
            .frame(width: 540, height: 290)
            .padding(.top, 24)

            Spacer(minLength: 0)
            HStack(spacing: 12) {
                BackButton(action: onBack)
                Button(action: refresh) {
                    HStack(spacing: 6) {
                        Image(systemName: "arrow.clockwise").rotationEffect(.degrees(turns * 360))
                        Text("Refresh Disks")
                    }
                }
                .controlSize(.large)
                .keyboardShortcut("r", modifiers: .command)
                .disabled(refreshing)
                ProminentButton("Continue", action: onContinue).disabled(disk.map { !kind.fits($0.bytes) } ?? true)
            }
            .padding(.bottom, 24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .animation(.soft(0.25), value: disks)
        .working {
            while !Task.isCancelled {
                await look()
                await rest(2)
            }
        }
    }

    private func look() async {
        let now = await Task.detached { ExternalDisk.list() }.value
        if disks != now { disks = now }
        // the same disk keeps its mark when it was plugged in again; one that is gone or too small loses it
        if let d = disk {
            let again = now.first { $0 == d } ?? now.first { $0.same(as: d) }
            if again != d || !kind.fits(d.bytes) { disk = again.flatMap { kind.fits($0.bytes) ? $0 : nil } }
        }
    }

    /// Looks again right now, with the list empty in the meantime so it can be seen.
    private func refresh() {
        refreshing = true
        disks = nil
        withAnimation(.easeInOut(duration: 0.7)) { turns += 1 }
        Task {
            await rest(0.6)
            await look()
            refreshing = false
        }
    }
}

private struct DiskRow: View {
    let disk: ExternalDisk
    let kind: DiskKind
    let chosen: Bool
    var action: () -> Void
    @State private var hovering = false

    private var fits: Bool { kind.fits(disk.bytes) }

    var body: some View {
        Button(action: action) {
            HStack(spacing: 14) {
                Image(systemName: "externaldrive")
                    .font(.system(size: 28))
                    .ink(chosen ? .tint : (fits ? .primary : .tertiary))
                    .frame(width: 40)
                VStack(alignment: .leading, spacing: 2) {
                    Text(disk.name).font(.system(size: 14, weight: .semibold)).ink(fits ? .primary : .secondary)
                    Text(fits ? disk.contents
                              : "Too small: " + kind.need)
                        .font(.system(size: 12))
                        .ink(fits ? .secondary : .red)
                        .lineLimit(1)
                }
                Spacer(minLength: 8)
                Text(disk.sizeText).font(.system(size: 13)).ink(.secondary).steadyDigits()
                Image(systemName: chosen ? "checkmark.circle.fill" : "circle")
                    .font(.system(size: 20))
                    .ink(chosen ? .tint : .quaternary)
            }
            .padding(.horizontal, 16)
            .frame(height: 64)
            .plate(chosen ? Color.accentColor.opacity(0.07) : Color(NSColor.controlBackgroundColor),
                        in: RoundedRectangle(cornerRadius: 14, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 14, style: .continuous)
                .strokeBorder(chosen ? Color.accentColor : Color.primary.opacity(hovering ? 0.25 : 0.1), lineWidth: chosen ? 2 : 1))
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .disabled(!fits)
        
        .onHover { hovering = fits && $0 }
        .accessibilityAddTraits(chosen ? .isSelected : [])
    }
}
