import SwiftUI

/// A Mac OS release on the timeline.
struct Release: Identifiable, Hashable {
    let id: String
    let name: String       // "Cheetah"
    let version: String    // "10.0"
    let year: Int
    let disc: String       // asset name of its install disc

    /// Only what TenLives can install today.
    static let timeline: [Release] = [
        Release(id: "cheetah", name: "Cheetah", version: "10.0", year: 2001, disc: "DiscCheetah"),
    ]
}

/// The second screen: the timeline -- year, install disc, name, version. Standard SwiftUI controls, no Liquid Glass.
struct TimelineView: View {
    private let releases = Release.timeline
    @State private var index = 0
    @State private var forward = true
    private let onBack: () -> Void
    private let onGo: () -> Void

    init(onBack: @escaping () -> Void = {}, onGo: @escaping () -> Void = {}) { self.onBack = onBack; self.onGo = onGo }

    private var current: Release { releases[index] }


    var body: some View {
        VStack(spacing: 0) {
            Text("TenLives")
                .font(.largeTitle.bold())
                .padding(.top, 30)

            yearLine
                .padding(.top, 20)

            HStack(spacing: 40) {
                arrow("chevron.left", label: "Previous") { step(-1) }

                Image(current.disc)
                    .resizable()
                    .aspectRatio(contentMode: .fit)
                    .frame(width: 250, height: 250)
                    .shadow(color: .black.opacity(0.18), radius: 16, y: 10)
                    .id(current.id)
                    .transition(.slides(from: forward ? .trailing : .leading))

                arrow("chevron.right", label: "Next") { step(1) }
            }
            .padding(.top, 26)

            VStack(spacing: 4) {
                Text(current.name)
                    .font(.title.weight(.semibold))
                    .fadingText()
                Text("Version \(current.version)")
                    .font(.title3)
                    .ink(.secondary)
                    .rollingText()
            }
            .padding(.top, 24)

            HStack(spacing: 12) {
                BackButton(huge: true, action: onBack)
                goButton.huge()
            }
            .padding(.top, 22)


            Spacer(minLength: 0)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .over(.topTrailing) {
            credit
                .padding(.top, 24)
                .padding(.trailing, 28)
        }
        .environment(\.colorScheme, .light)
        .animation(.soft(0.35), value: index)
        .arrowKeys(step)
    }

    /// The timeline: a divider across the window with the year in a capsule.
    private var yearLine: some View {
        HStack(spacing: 14) {
            VStack { Divider() }
            Text(String(current.year))
                .font(.title2.weight(.semibold))
                .steadyDigits()
                .rollingText(Double(current.year))
                .padding(.horizontal, 18)
                .padding(.vertical, 8)
                .yearCapsule()
            VStack { Divider() }
        }
    }

    /// Go: the one Liquid Glass control on this screen, like Get Started.
    @ViewBuilder private var goButton: some View {
        let button = Button {
            onGo()
        } label: {
            Text("Go").frame(minWidth: 80)
        }
        .keyboardShortcut(.defaultAction)
        button.prominent()
    }

    private var credit: some View {
        VStack(spacing: 8) {
            Text("By Jab Bonstein")
                .font(.callout)
                .ink(.secondary)
            HStack(spacing: 8) {
                logoLink("GitHub", url: "https://github.com/")
                logoLink("Reddit", url: "https://www.reddit.com/")
            }
        }
    }

    private func logoLink(_ asset: String, url: String) -> some View {
        Link(destination: URL(string: url)!) {
            Image(asset)
                .resizable()
                .frame(width: 22, height: 22)
                .padding(4)
        }
        .help(asset)
        .buttonStyle(.plain)
    }

    private func arrow(_ symbol: String, label: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.title2.weight(.semibold))
                .frame(width: 28, height: 28)
        }
        .accessibilityLabel(label)
        .huge()
        .circleButton()
    }

    private func step(_ by: Int) {
        let i = min(max(index + by, 0), releases.count - 1)
        guard i != index else { return }
        forward = by > 0
        index = i
    }
}

private extension View {
    /// The year label: a plain white capsule with a hairline border (no Liquid Glass).
    func yearCapsule() -> some View {
        self.plate(Color.white, in: Capsule())
            .overlay(Capsule().strokeBorder(Color.black.opacity(0.12), lineWidth: 1))
    }
}

#Preview {
    TimelineView().frame(width: 820, height: 580)
}
