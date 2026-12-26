import SwiftUI
import UniformTypeIdentifiers

/// What TenLives accepts as an installer: disk images (.dmg) and CD images (.iso, .cdr, .toast).
let installerTypes: [UTType] = [.diskImage] + ["iso", "cdr", "toast"].compactMap { UTType(filenameExtension: $0) }

func isInstallerImage(_ url: URL) -> Bool {
    guard let t = UTType(filenameExtension: url.pathExtension) else { return false }
    return installerTypes.contains { t.conforms(to: $0) }
}

/// Asks for the user's own Cheetah install disc image: drop it here or choose it.
struct ChooseInstallerView: View {
    var onBack: () -> Void = {}
    var onChoose: () -> Void = {}
    var onDrop: (URL) -> Void = { _ in }
    @State private var targeted = false

    var body: some View {
        VStack(spacing: 0) {
            Image("DiscCheetah")
                .resizable()
                .aspectRatio(contentMode: .fit)
                .frame(width: 150, height: 150)
                .shadow(color: .black.opacity(0.15), radius: 10, y: 6)
                .padding(.top, 40)

            Text("Choose your Cheetah installer")
                .font(.largeTitle.bold())
                .padding(.top, 18)

            Text("Pick the .iso or .dmg of your Mac OS X 10.0 install disc.\nTenLives only reads it; nothing on it is changed.")
                .font(.title3)
                .ink(.secondary)
                .multilineTextAlignment(.center)
                .padding(.top, 6)

            dropZone
                .padding(.top, 26)

            Spacer(minLength: 0)

            BackButton(action: onBack)
                .padding(.bottom, 24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    private var dropZone: some View {
        VStack(spacing: 12) {
            Image(systemName: "arrow.down.doc")
                .font(.system(size: 30, weight: .regular))
                .ink(targeted ? .color(.accentColor) : .secondary)
                .bounces(on: targeted)
            Text("Drop a disc image here")
                .font(.headline)
                .ink(targeted ? .color(.accentColor) : .primary)
            chooseButton
                .controlSize(.large)
        }
        .frame(width: 420, height: 170)
        .plate(targeted ? Color.accentColor.opacity(0.08) : Color.primary.opacity(0.03),
                    in: RoundedRectangle(cornerRadius: 18, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 18, style: .continuous)
            .strokeBorder(targeted ? Color.accentColor : Color.primary.opacity(0.18),
                          style: StrokeStyle(lineWidth: 1.5, dash: [7, 5])))
        .animation(.soft(0.2), value: targeted)
        .dropsFiles($targeted) { urls in
            guard let url = urls.first(where: isInstallerImage) else { return false }
            onDrop(url)
            return true
        }
    }

    @ViewBuilder private var chooseButton: some View {
        let button = Button("Choose…", action: onChoose)
            .keyboardShortcut(.defaultAction)
        button.prominent()
    }
}
