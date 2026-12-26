import SwiftUI

/// The first screen: the TenLives cheetah in the middle of the icon's sky, and Get Started.
struct WelcomeView: View {
    var onStart: () -> Void = {}

    var body: some View {
        VStack(spacing: 0) {
            Image("CheetahBare")
                .resizable()
                .aspectRatio(contentMode: .fit)
                .frame(width: 400)

            VStack(spacing: 6) {
                Text("TenLives")
                    .font(.system(size: 30, weight: .semibold))
                    .ink(.primary)
                Text("Run Mac OS X Cheetah natively on your Intel Mac.")
                    .font(.system(size: 15))
                    .ink(.secondary)
            }
            .multilineTextAlignment(.center)
            .padding(.top, 28)

            getStarted
                .huge()
                .padding(.top, 32)
        }
        .environment(\.colorScheme, .light)
        .frame(width: 820, height: 580)
    }

    @ViewBuilder private var getStarted: some View {
        let button = Button("Get Started", action: onStart)
        .keyboardShortcut(.defaultAction)
        button.prominent()
    }
}

/// The app icon's background, measured from the icon row by row (near-white to Aqua blue), lightened towards white.
struct IconSky: View {
    var body: some View {
        LinearGradient(stops: Self.stops.map { stop in
            let k = 0.15 + 0.40 * stop.location			// towards white: 15% at the top, 55% at the bottom
            return Gradient.Stop(color: Color(red: stop.r + (1 - stop.r) * k, green: stop.g + (1 - stop.g) * k,
                                              blue: stop.b + (1 - stop.b) * k), location: stop.location)
        }, startPoint: .top, endPoint: .bottom)
    }

    private struct S { let r, g, b, location: Double }
    private static let stops: [S] = [
        S(r: 0.957, g: 0.969, b: 1.000, location: 0.00),
        S(r: 0.957, g: 0.969, b: 1.000, location: 0.063),
        S(r: 0.918, g: 0.957, b: 1.000, location: 0.125),
        S(r: 0.847, g: 0.922, b: 1.000, location: 0.188),
        S(r: 0.773, g: 0.890, b: 1.000, location: 0.250),
        S(r: 0.702, g: 0.855, b: 1.000, location: 0.313),
        S(r: 0.624, g: 0.816, b: 1.000, location: 0.375),
        S(r: 0.553, g: 0.784, b: 1.000, location: 0.438),
        S(r: 0.475, g: 0.757, b: 1.000, location: 0.500),
        S(r: 0.400, g: 0.722, b: 1.000, location: 0.563),
        S(r: 0.329, g: 0.686, b: 1.000, location: 0.626),
        S(r: 0.251, g: 0.651, b: 0.996, location: 0.688),
        S(r: 0.173, g: 0.620, b: 1.000, location: 0.751),
        S(r: 0.094, g: 0.580, b: 1.000, location: 0.813),
        S(r: 0.016, g: 0.553, b: 0.996, location: 0.876),
        S(r: 0.000, g: 0.537, b: 1.000, location: 0.938),
        S(r: 0.000, g: 0.537, b: 1.000, location: 1.00),
    ]
}

#Preview {
    WelcomeView()
}
