import SwiftUI

/// The last page: the disk is finished and ejected, and this is what to do with it.
struct ReadyView: View {
    let kind: DiskKind
    var name = ""                   // as the user called it
    var onBack: () -> Void = {}
    var onDone: () -> Void = {}

    var body: some View {
        VStack(spacing: 0) {
            Image(systemName: "checkmark.circle.fill")
                .font(.system(size: 60, weight: .regular))
                .ink(.green)
                .frame(height: 72)
                .padding(.top, 40)
            StepHeader(title: "Your Disk Is Ready", text: "It has been ejected, so you can unplug it now.").padding(.top, 10)
            nextSteps.padding(.top, 24)
            HStack(spacing: 5) {
                Text("Something doesn’t work?").ink(.secondary)
                Button("Report an Issue…") { ReportWindow.show() }.buttonStyle(.link)
            }
            .font(.system(size: 12)).padding(.top, 14)
            Spacer(minLength: 0)
            HStack(spacing: 12) {
                BackButton(action: onBack)
                ProminentButton("Done", action: onDone)
            }
            .padding(.bottom, 24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    private var shown: String { let n = DiskKind.tidy(name); return n.isEmpty ? kind.usualName : n }

    private var nextSteps: some View {
        VStack(alignment: .leading, spacing: 14) {
            step(1, "Plug the disk into the Intel Mac.")
            step(2, "Turn that Mac on and hold down the Option key until you see disks.")
            step(3, "Choose the CD, \(kind == .installerOnly ? shown : DiskKind.installerOnly.usualName). It starts by itself.")
            if kind == .startup { step(4, "In the Installer, choose \(shown) on this same disk.") }
        }
        .padding(22)
        .frame(width: 480, alignment: .leading)
        .plate(Color(NSColor.controlBackgroundColor), in: RoundedRectangle(cornerRadius: 14, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 14, style: .continuous).strokeBorder(Color.primary.opacity(0.08)))
    }
    private func step(_ n: Int, _ text: String) -> some View {
        HStack(spacing: 12) {
            Image(systemName: "\(n).circle.fill").font(.system(size: 22)).ink(.tint)
            Text(text).font(.system(size: 14))
        }
    }
}
