import SwiftUI

/// One picture of the welcome video before and after, made on this Mac from the chosen disc (cheetah/setup/compare.py). The video is Apple's, so none of it comes with the app.
@MainActor
final class FilmCompare: ObservableObject {
    enum State: Equatable { case idle, working, ready, failed }
    @Published private(set) var state = State.idle
    private(set) var before: NSImage?, after: NSImage?
    private var process: Process?, made: URL?

    /// Takes a second. Called when the page appears, so the pictures are there when someone asks.
    func make(from disc: URL) {
        guard state != .working, made != disc || state == .failed else { return }
        state = .working; made = disc
        let out = Kit.url("build/compare"), p = Process()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/python3"); p.currentDirectoryURL = Kit.root
        p.arguments = ["-I", Kit.url("cheetah/setup/compare.py").path, disc.path, out.path]
        p.standardOutput = FileHandle.nullDevice; p.standardError = FileHandle.nullDevice; p.standardInput = FileHandle.nullDevice
        p.terminationHandler = { [weak self] p in
            let good = p.terminationStatus == 0
            Task { @MainActor in
                guard let self, self.process === p else { return }
                self.process = nil
                self.before = good ? NSImage(contentsOf: out.appendingPathComponent("before.bmp")) : nil
                self.after = good ? NSImage(contentsOf: out.appendingPathComponent("after.jpg")) : nil
                self.state = self.before != nil && self.after != nil ? .ready : .failed
            }
        }
        do { try p.run(); process = p } catch { state = .failed }
    }

    /// Before a build: nothing else may have the disc open.
    func stop() async {
        guard let p = process else { return }
        process = nil; state = .idle; made = nil; p.terminate()
        while p.isRunning { await rest(0.05) }
    }
}

/// "What's the difference?": the same moment of the video twice.
struct DifferenceView: View {
    @ObservedObject var film: FilmCompare
    let disc: URL?
    var onDone: () -> Void

    var body: some View {
        VStack(spacing: 0) {
            Text("The Welcome Video").font(.title2.bold())
            Text("The same moment, before and after.").ink(.secondary).padding(.top, 4)
            HStack(spacing: 16) {
                picture(film.before, "Original")
                picture(film.after, "Upscaled")
            }
            .padding(.top, 18)
            Text("The upscaled video also moves more smoothly: 60 pictures a second instead of 30.")
                .font(.callout).ink(.secondary).padding(.top, 14)
            ProminentButton("Done", action: onDone).padding(.top, 18)
        }
        .padding(24)
        .working { if let disc, film.state != .ready { film.make(from: disc) } }
    }

    private func picture(_ i: NSImage?, _ name: String) -> some View {
        VStack(spacing: 8) {
            ZStack {
                if film.state == .ready, let i { Image(nsImage: i).resizable().interpolation(.medium).aspectRatio(4 / 3, contentMode: .fit).accessibilityLabel("\(name) welcome video") }
                else if film.state == .failed { Text("This disc’s video can’t be shown.").ink(.secondary) }
                else { ProgressView() }
            }
            .frame(width: 364, height: 273)
            .plate(Color.primary.opacity(0.05), in: Rectangle())
            .clipShape(RoundedRectangle(cornerRadius: 10, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 10, style: .continuous).strokeBorder(Color.primary.opacity(0.12)))
            Text(name).font(.system(size: 14, weight: .semibold))
        }
    }
}
