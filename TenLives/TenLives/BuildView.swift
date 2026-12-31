import SwiftUI

/// Builds Cheetah for Intel from the checked disc and puts it on the chosen disk (cheetah/release/build_release.py). Everything it has to ask comes first:
/// whether the disk may be erased, and the password. Pause holds it where it is; Stop ends it for good.
struct BuildView: View {
    @ObservedObject var run: ScriptRunner
    let ready: Bool                 // there is a disc
    var apps = 0                    // how many the user added
    let kind: DiskKind
    @Binding var disk: ExternalDisk?
    @Binding var name: String       // of the installed disk, or of the installer
    @Binding var upscale: Bool      // the welcome video
    let film: FilmCompare
    let disc: URL?
    var onStart: (ExternalDisk) -> Void = { _ in }
    var onBack: () -> Void = {}
    var onContinue: () -> Void = {}
    @State private var leaving = false
    @State private var confirming = false
    @State private var comparing = false
    @State private var bar: CGFloat = 28            // height of the window's title bar
    @State private var there: ExternalDisk?         // the chosen disk, when it is plugged in right now
    @State private var looked = false               // (it takes a moment to know)

    private var failed: PipelineStep? { run.state == .failed ? run.stages.steps.first { $0.state == "failed" } : nil }

    /// macOS keeps the disk from this app (write_disk.py's PRIVACY): only the user can change that
    private var blocked: Bool { failed?.detail.contains("Full Disk Access") ?? false }

    /// what went wrong, when no step says it itself
    private var problem: String? {
        guard run.state == .failed, failed?.detail.isEmpty ?? true else { return nil }
        return run.stages.message.isEmpty ? run.lastLines.last ?? "The build stopped." : run.stages.message
    }
    private var flashing: Bool { zip(run.stages.steps, run.shown).contains { $0.name == "Flashing Disk" && $1 == "active" } }

    private var title: String {
        switch run.state {
        case .idle: return "Create Cheetah for Intel Macs"
        case .succeeded: return "Your Disk Is Ready"
        case .failed: return failed?.name.hasSuffix(" Disk") == true ? "The Disk Isn’t Finished" : "Cheetah Isn’t Finished"
        default: return "Creating Cheetah for Intel Macs"
        }
    }

    var body: some View {
        VStack(spacing: 0) {
            Text(title)
                .font(.largeTitle.bold())
                .fadingText()
                .padding(.top, run.state == .idle ? 22 : 0)
                .padding(.bottom, run.state == .idle ? 0 : bar)             // in the middle between the window's edge and the list: as much below it as above

            if run.state == .idle { beforehand } else { building }

            HStack(spacing: 12) {
                switch run.state {
                case .running, .paused:
                    BackButton { leaving = true }
                    Button("Stop") { run.stop() }.controlSize(.large)
                    if run.state == .running {
                        Button("Pause") { run.pause() }.controlSize(.large)
                    } else {
                        ProminentButton("Resume") { run.resume() }
                    }
                case .stopping:
                    BackButton {}.disabled(true)
                    Button("Stopping…") {}.controlSize(.large).disabled(true)
                case .succeeded:
                    BackButton(action: onBack)
                    ProminentButton("Continue", action: onContinue)
                case .idle, .stopped, .failed:
                    BackButton(action: onBack)
                    if blocked {
                        Button("Open Privacy Settings") { NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_AllFiles")!) }.controlSize(.large)
                    }
                    ProminentButton(run.state == .idle ? "Create…" : run.state == .stopped ? "Continue…" : "Try Again…") { confirming = true }.disabled(!ready || there == nil)
                }
            }
            .padding(.bottom, 24)
            // (on this row and not on the page: Big Sur knows only one question for a view)
            .asks("Stop and go back?", $leaving, button: "Stop and Go Back", message: flashing ? "The disk can’t be used until it is written again. Everything else is kept."
                  : "Everything finished so far is kept. Next time it goes on from there.") {
                Task { await run.stopAndWait(); onBack() }
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .under { GeometryReader { g in Color.clear.onAppear { bar = g.safeAreaInsets.top > 0 ? g.safeAreaInsets.top : 28 } } }
        .animation(.soft(0.25), value: run.state)
        .working {
            while !Task.isCancelled {
                if !run.busy {
                    let now = await Task.detached { ExternalDisk.list() }.value
                    let d = disk.flatMap { c in now.first { $0 == c } ?? now.first { $0.same(as: c) } ?? c.wiped(in: now) }
                    if there != d { there = d }
                    if !looked { looked = true }
                }
                await rest(2)
            }
        }
        .asks("Erase “\(there?.name ?? "")” (\(there?.sizeText ?? ""))?", $confirming, button: "Erase and Create",
              message: "\(there?.contents ?? ""). Everything on this disk will be lost, and this can’t be undone. It is erased at the end, when the installer is ready.") {
            if let there { disk = there; onStart(there) }
        }
    }

    /// Before it starts: the disc from the screens before, and the disk it goes to.
    private var beforehand: some View {
        VStack(spacing: 0) {
            Text("From your own copy of Mac OS X" + (apps == 0 ? "" : apps == 1 ? ", with the app you added" : ", with the \(apps) apps you added"))
                .font(.title3).ink(.secondary)
                .padding(.top, 6)
            Image("DiscCheetah")
                .resizable().aspectRatio(contentMode: .fit)
                .frame(width: 208, height: 208)
                .shadow(color: .black.opacity(0.16), radius: 13, y: 6)
                .padding(.top, 16)
                .accessibilityLabel("Your Mac OS X disc")
            choices.padding(.top, 18)
            Text(looked && there == nil ? "“\(disk?.name ?? "The disk")” is not connected. Plug it in again to go on." : "macOS asks for your password first. After that you can walk away: this takes a few minutes.")
                .font(.callout).ink(looked && there == nil ? .red : .secondary)
                .padding(.top, 14)
            Spacer(minLength: 0)
        }
    }

    /// What it is going to be called, and the video. (The disk was chosen before, and the question before erasing names it.)
    private var choices: some View {
        VStack(spacing: 0) {
            HStack(spacing: 14) {
                Image(systemName: "character.cursor.ibeam").font(.system(size: 18)).ink(.tint).frame(width: 32)
                VStack(alignment: .leading, spacing: 2) {
                    Text(kind.nameQuestion).font(.system(size: 14))
                    Text("Also shown in the startup menu").font(.system(size: 12)).ink(.secondary).lineLimit(1)
                }
                Spacer(minLength: 8)
                TextField(kind.usualName, text: $name)
                    .textFieldStyle(.roundedBorder).font(.system(size: 13)).frame(width: 220)
                    .changed(name) { now in let t = DiskKind.typed(now); if t != now { name = t } }
                    .accessibilityLabel(kind.nameQuestion)
            }
            .frame(height: 56)
            line
            HStack(spacing: 14) {
                Image(systemName: "wand.and.stars").font(.system(size: 18)).ink(.tint).frame(width: 32)
                VStack(alignment: .leading, spacing: 2) {
                    Text("Upscale the welcome video").font(.system(size: 14))
                    Button("What’s the difference?") { comparing = true }
                        .buttonStyle(.link).font(.system(size: 12))
                        .onReceive(NotificationCenter.default.publisher(for: .init("tl-compare"))) { _ in comparing.toggle() }           // (tests)
                        .sheet(isPresented: $comparing) { DifferenceView(film: film, disc: disc) { comparing = false } }
                }
                Spacer(minLength: 8)
                Toggle("Upscale the welcome video", isOn: $upscale).labelsHidden().toggleStyle(.switch)
            }
            .frame(height: 56)
        }
        .padding(.horizontal, 16).frame(width: 560)
        .plate(Color(NSColor.controlBackgroundColor), in: RoundedRectangle(cornerRadius: 14, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 14, style: .continuous).strokeBorder(Color.primary.opacity(0.1)))
        .working { if let disc { film.make(from: disc) } }          // the two pictures are there before anyone asks
    }
    private var line: some View { Rectangle().fill(Color.primary.opacity(0.07)).frame(height: 1).padding(.leading, 46) }

    /// While it runs: one list, one line a step, and the total below it.
    private var building: some View {
        VStack(spacing: 0) {
            GeometryReader { space in                                   // the list takes all the room there is
                ScrollViewReader { scroll in
                    ScrollView {
                        StageList(run: run, height: StageList.row(for: run.stages.steps.count, in: space.size.height, failed: run.state == .failed))
                            .frame(maxWidth: .infinity)
                    }
                    .restsWhenItFits()
                    // what is being worked on stays in view, unless it is all visible anyway
                    .changed(run.shown.firstIndex(of: "active")) { now in
                        if let now { withAnimation(.soft(0.4)) { scroll.scrollTo(max(0, now - 1), anchor: .top) } }
                    }
                }
            }
            .over { if run.stages.steps.isEmpty && run.busy { ProgressView() } }

            if let problem {
                Text(problem)
                    .font(.callout).ink(.red).lineLimit(3).multilineTextAlignment(.center)
                    .frame(maxWidth: StageList.width).padding(.top, 10)
            }
            TotalBar(run: run)
                .opacity(run.state == .running && run.stages.steps.isEmpty ? 0 : 1)
                .padding(.top, 14).padding(.bottom, 16)
        }
    }
}

/// The bar at the bottom: how far everything together is, and how long it still takes.
struct TotalBar: View {
    @ObservedObject var run: ScriptRunner
    @ObservedObject private var clock: BarClock
    init(run: ScriptRunner) { self.run = run; clock = run.bars }

    /// the time its bar still needs, so that the two never disagree
    private var left: Double? { let t = clock.board.total; return t.speed > 0 ? t.rest : nil }

    private var text: String {
        switch run.state {
        case .succeeded: return "Finished"
        case .paused: return "Paused" + (left.map { ", " + Self.about($0) + " left after you press Resume" } ?? "")
        case .stopping: return "Stopping…"
        case .running where run.stages.message.hasPrefix("Waiting"): return run.stages.message
        case .running: return left.map { "Total time remaining: " + Self.about($0) } ?? "Working out the time remaining…"
        case .stopped: return "Stopped. Everything finished so far is kept."
        case .failed: return "Stopped here. Everything finished before is kept."
        default: return " "
        }
    }

    /// "about 12 minutes"; a number that is only an estimate shouldn't jump about every second
    static func about(_ s: Double) -> String {
        if s < 50 { return "less than a minute" }
        let m = Int((s / 60).rounded(.up))
        if m < 60 { return "about \(m) minute\(m == 1 ? "" : "s")" }
        let h = m / 60, r = m % 60 / 5 * 5
        return "about \(h) hour\(h == 1 ? "" : "s")" + (r == 0 ? "" : " \(r) minutes")
    }

    var body: some View {
        let t = run.state == .succeeded ? EvenPace.finished : clock.board.total
        VStack(spacing: 9) {
            HStack(alignment: .firstTextBaseline) {
                Text(text).font(.system(size: 15, weight: .semibold))
                Spacer()
                Text("\(t.percent)%").font(.system(size: 15, weight: .semibold)).steadyDigits().ink(.secondary)
            }
            Bar(value: t.shown, color: run.state == .paused ? .orange : run.state == .succeeded ? .green : run.state == .failed ? .red : run.state == .running ? .blue : .gray)
        }
        .frame(width: StageList.width)
        .help(run.state == .failed ? "Details are in build/cheetah/build_release.log" : "")
    }
}

/// The regular progress bar of macOS 27, the same on every macOS: 8 points, a light groove with a fine edge.
/// (The system's own goes grey when another window is in front, which is where this one spends most of its time.)
struct Bar: View {
    let value: Double
    var color = Color.accentColor
    var height: CGFloat = 8

    var body: some View {
        Capsule().fill(Color.primary.opacity(0.06))
            .overlay(Capsule().strokeBorder(Color.primary.opacity(0.07), lineWidth: 0.5))
            .over(.leading) {
                GeometryReader { g in
                    Capsule().fill(color).frame(width: value > 0 ? max(height, g.size.width * min(1, value)) : 0)
                }
            }
            .frame(height: height)
            .accessibilityElement().accessibilityValue("\(Int(value * 100)) percent")
    }
}

/// All steps in one card, a line each.
struct StageList: View {
    @ObservedObject var run: ScriptRunner
    var height: CGFloat = 50                // of a line
    static let width: CGFloat = 720

    /// lines that fill the room, within reason
    static func row(for steps: Int, in room: CGFloat, failed: Bool = false) -> CGFloat {
        let n = CGFloat(max(1, steps)), text: CGFloat = failed ? 34 : 0             // what went wrong stands below its step
        return min(46, max(33, ((room - gap * (n - 1) - text) / n).rounded(.down)))
    }
    static let gap: CGFloat = 2              // the colours reach the edges; one white line from side to side between two steps

    var body: some View {
        VStack(spacing: Self.gap) {
            ForEach(run.stages.steps) { step in
                StageRow(step: step, look: look(step), clock: run.bars, height: height).id(step.id)
            }
        }
        .plate(Color(NSColor.controlBackgroundColor), in: Rectangle())
        .clipShape(RoundedRectangle(cornerRadius: 16, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 16, style: .continuous).strokeBorder(Color.primary.opacity(0.09)))
        .opacity(run.stages.steps.isEmpty ? 0 : 1)
        .frame(width: Self.width)
    }

    private func look(_ step: PipelineStep) -> StageRow.Look {
        switch step.id < run.shown.count ? run.shown[step.id] : step.state {          // as shown: finished only when its bar is full
        case "done": return .done
        case "failed": return .failed
        case "active": return run.state == .running ? .active : run.state == .paused ? .paused : .stopped
        default: return step.detail == "Stopped here" && !run.busy ? .stopped : .waiting
        }
    }
}

/// One step on one line: symbol, name, and while it runs its own bar with its percent, and "8.3 MB/s" for a download. What exactly it is doing is in the tooltip.
struct StageRow: View {
    enum Look: Equatable {
        case waiting, active, paused, stopped, done, failed
        /// blue while it works, green when it is done, red when it failed, orange while paused, grey when it was stopped
        var color: Color? {
            switch self {
            case .waiting: return nil
            case .active: return .blue
            case .paused: return .orange
            case .stopped: return .gray
            case .done: return .green
            case .failed: return .red
            }
        }
        var symbol: String? {
            switch self {
            case .waiting, .active: return nil
            case .paused: return "pause.circle.fill"
            case .stopped: return "stop.circle.fill"
            case .done: return "checkmark.circle.fill"
            case .failed: return "xmark.circle.fill"
            }
        }
    }
    let step: PipelineStep
    let look: Look
    let clock: BarClock
    var height: CGFloat = 50

    /// it has a bar: it runs, or it did when everything was held
    private var moving: Bool { look == .active || look == .paused || (look == .stopped && step.state == "active") }

    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            HStack(spacing: 14) {
                Group {
                    if let s = look.symbol, let c = look.color { Image(systemName: s).ink(.color(c)) }
                    else { Circle().fill(look.color ?? Color(NSColor.quaternaryLabelColor)).frame(width: look == .active ? 11 : 9, height: look == .active ? 11 : 9) }
                }
                .font(.system(size: 20)).frame(width: 22)
                Text(step.name)
                    .font(.system(size: 15, weight: moving ? .semibold : .regular))
                    .ink(look == .waiting ? .tertiary : .primary)
                    .lineLimit(1).fixedSize()
                Spacer(minLength: 0)
                if moving {
                    if look == .active, step.label.hasSuffix("/s") { Text(step.label).font(.system(size: 13)).ink(.secondary).steadyDigits().lineLimit(1).fixedSize() }
                    StepBar(clock: clock, step: step.id, color: look.color ?? .blue)
                }
                else if look == .stopped { Text("Stopped").font(.system(size: 13)).ink(.secondary) }
            }
            .frame(height: height)
            if look == .failed, !step.detail.isEmpty {
                Text(step.detail).font(.system(size: 13)).ink(.red).fixedSize(horizontal: false, vertical: true).padding(.leading, 36).padding(.bottom, 12)
            }
        }
        .padding(.horizontal, 20)
        .plate((look.color ?? .clear).opacity(look == .waiting ? 0 : look == .stopped ? 0.16 : 0.13), in: Rectangle())
        .animation(.soft(0.3), value: look)
        .contentShape(Rectangle())
        .help(step.detail)
    }
}

/// the part of a line that moves
private struct StepBar: View {
    @ObservedObject var clock: BarClock
    let step: Int
    let color: Color
    var body: some View {
        let p = step < clock.board.paces.count ? clock.board.paces[step] : EvenPace()
        Bar(value: p.shown, color: color).frame(width: 272)
        Text("\(p.percent)%").font(.system(size: 15, weight: .medium)).ink(.secondary).steadyDigits().frame(width: 46, alignment: .trailing)
    }
}
