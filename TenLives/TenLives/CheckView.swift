import SwiftUI

/// Verifies the chosen install disc, read-only: one ring around the disc fills green, and below it stands what is being tested.
struct CheckView: View {
    @ObservedObject var check: InstallerCheck
    var onBack: () -> Void = {}
    var onChooseAnother: () -> Void = {}
    var onContinue: () -> Void = {}

    private var failed: Bool { check.failure != nil }
    /// the running test counts as half done, so the ring keeps moving
    private var filled: Double { (Double(check.completed) + (check.current == nil ? 0 : 0.5)) / Double(check.steps.count) }

    var body: some View {
        VStack(spacing: 0) {
            Text(failed ? "This Disk Can’t Be Used" : check.passed ? "Disk Verified" : "Verifying Disk")
                .font(.largeTitle.bold())
                .fadingText()
                .padding(.top, 48)

            Text(check.image.lastPathComponent)
                .font(.title3)
                .ink(.secondary)
                .lineLimit(1)
                .truncationMode(.middle)
                .frame(maxWidth: 520)
                .padding(.top, 6)

            disc.padding(.top, 28)

            Text(status)
                .font(.title2.weight(.semibold))
                .ink(failed ? .red : .primary)
                .multilineTextAlignment(.center)
                .fixedSize(horizontal: false, vertical: true)
                .frame(maxWidth: 560)
                .fadingText()
                .padding(.top, 24)

            Spacer(minLength: 0)

            HStack(spacing: 12) {
                BackButton(action: onBack)
                Button("Choose Another…", action: onChooseAnother).controlSize(.large)
                ProminentButton("Continue", action: onContinue).disabled(!check.passed)
            }
            .padding(.bottom, 24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .animation(.soft(0.3), value: check.steps.map(\.state))
        .working(on: ObjectIdentifier(check)) { await check.run() }
    }

    private var status: String {
        if let why = check.failure { return why }
        if check.passed { return "Mac OS X \(check.version ?? "10.0")" + (check.build.map { " (\($0))" } ?? "") + " is complete" }
        return check.current?.title ?? check.steps.last { $0.state == .passed }?.title ?? check.steps[0].title
    }

    private var disc: some View {
        ZStack {                                                    // the ring sits right on the edge of the disc
            Image("DiscCheetah")
                .resizable()
                .aspectRatio(contentMode: .fit)
                .frame(width: 258, height: 258)
            Circle().stroke(Color(NSColor.windowBackgroundColor), lineWidth: 13)
            Circle().stroke(Color.primary.opacity(0.08), lineWidth: 13)
            Circle()
                .trim(from: 0, to: filled)
                .stroke(failed ? Color.red : Color.green, style: StrokeStyle(lineWidth: 13, lineCap: .round))
                .rotationEffect(.degrees(-90))
                .animation(.soft(0.45), value: filled)
        }
        .frame(width: 250, height: 250)
        .accessibilityElement()
        .accessibilityLabel(status)
        .accessibilityValue("\(check.completed) of \(check.steps.count)")
    }
}
