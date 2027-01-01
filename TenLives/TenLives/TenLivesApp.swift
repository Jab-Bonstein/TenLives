import SwiftUI

@main
struct TenLivesApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate

    init() { SelfTest.runIfAsked() }

    var body: some Scene {
        WindowGroup {
            RootView()
        }
        .windowStyle(.hiddenTitleBar)
        .fixedSize()
        .commands {
            CommandGroup(replacing: .newItem) {}                    // one window
            ReportCommands()
        }
    }
}

private extension Scene {
    func fixedSize() -> some Scene { if #available(macOS 13, *) { return windowResizability(.contentSize) } else { return self } }
}

/// Help > Report an Issue…
struct ReportCommands: Commands {
    var body: some Commands {
        CommandGroup(replacing: .help) {
            Button("Report an Issue…") { ReportWindow.show() }
        }
    }
}

/// Welcome -> timeline -> (Apple's developer tools, when missing) -> choose installer -> verify it -> kind of disk -> which disk -> apps -> build and write -> ready.
/// Screens slide left as you go forward, right as you go back.
struct RootView: View {
    @ObservedObject private var setup = Setup.shared
    @ObservedObject private var updater = Updater.shared
    @State private var choosingInstaller = false

    /// The sky belongs to the welcome and timeline; the setup steps use the plain window background.
    private var onSetupStep: Bool { setup.screen != .welcome && setup.screen != .timeline }

    var body: some View {
        ZStack {
            screen.transition(.slides(from: setup.goingBack ? .leading : .trailing))
        }
        .frame(width: 820, height: 580)
        .clipped()
        .under {
            ZStack {
                IconSky().opacity(onSetupStep ? 0 : 1)
                Color(NSColor.windowBackgroundColor).opacity(onSetupStep ? 1 : 0)
            }
            .ignoresSafeArea()
            .animation(.soft(0.45), value: onSetupStep)
        }
        .onAppear { if CommandLine.arguments.contains("-report") { ReportWindow.show() }; if setup.screen == .welcome { updater.look() } }
        .changed(setup.screen) { if $0 == .welcome { updater.look() } }
        .sheet(isPresented: $updater.showing) { UpdateView(updater: updater) }
        .fileImporter(isPresented: $choosingInstaller, allowedContentTypes: installerTypes) { result in
            if case .success(let url) = result { setup.verify(url) }
        }
        .fileDialog("Choose your Mac OS X 10.0 Cheetah installer (.iso or .dmg)", "Choose")
    }

    @ViewBuilder private var screen: some View {
        switch setup.screen {
        case .welcome:
            WelcomeView { setup.go(.timeline) }
        case .timeline:
            TimelineView(onBack: setup.back, onGo: setup.pickCheetah)
        case .tools:
            ToolsView(tools: setup.tools, onBack: setup.back, onContinue: { setup.go(.choose) })
        case .choose:
            ChooseInstallerView(onBack: setup.back, onChoose: { choosingInstaller = true }, onDrop: setup.verify)
        case .check(let url):
            CheckView(check: setup.check(of: url), onBack: setup.back, onChooseAnother: { choosingInstaller = true }, onContinue: { setup.go(.diskType) })
                .id(url)
        case .diskType:
            DiskTypeView(kind: $setup.kind, onBack: setup.back, onContinue: { setup.go(.disk) })
        case .disk:
            DiskPickerView(kind: setup.kind ?? .installerOnly, disk: $setup.disk,
                           onBack: setup.back, onContinue: { setup.go(.apps) })
        case .apps:
            AppsView(shelf: setup.apps, room: setup.roomForApps,
                     onBack: setup.back, onContinue: setup.goBuild)
        case .build:
            BuildView(run: setup.build, ready: setup.image != nil, apps: setup.apps.items.filter { $0.state == .good }.count, kind: setup.kind ?? .installerOnly, disk: $setup.disk,
                      name: Binding(get: { setup.names[setup.kind ?? .installerOnly] ?? (setup.kind ?? .installerOnly).usualName }, set: { setup.names[setup.kind ?? .installerOnly] = $0 }),
                      upscale: $setup.upscale, film: setup.film, disc: setup.image,
                      onStart: setup.startBuild, onBack: setup.back, onContinue: { setup.go(.ready) })
        case .ready:
            ReadyView(kind: setup.kind ?? .installerOnly, name: setup.names[setup.kind ?? .installerOnly] ?? "", onBack: setup.back, onDone: { setup.build.reset(); setup.go(.welcome, back: true) })
        }
    }
}
