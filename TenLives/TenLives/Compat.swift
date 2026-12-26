import SwiftUI
import UniformTypeIdentifiers

/// TenLives runs on macOS 11 Big Sur and later. Everything the app uses that is newer goes through here: the newest look where the Mac has it,
/// the closest thing where it doesn't. `-old` on the command line shows Big Sur's version on any Mac (testing).
let bigSur = CommandLine.arguments.contains("-old")

/// A colour or one of the system's text strengths.
enum Ink {
    case primary, secondary, tertiary, quaternary, tint, color(Color)
    static let red = Ink.color(.red), green = Ink.color(.green)

    var color: Color {
        switch self {
        case .primary: return .primary
        case .secondary: return .secondary
        case .tertiary: return Color(NSColor.tertiaryLabelColor)
        case .quaternary: return Color(NSColor.quaternaryLabelColor)
        case .tint: return .accentColor
        case .color(let c): return c
        }
    }
    @available(macOS 12, *) var style: AnyShapeStyle {
        switch self {
        case .primary: return AnyShapeStyle(.primary)
        case .secondary: return AnyShapeStyle(.secondary)
        case .tertiary: return AnyShapeStyle(.tertiary)
        case .quaternary: return AnyShapeStyle(.quaternary)
        case .tint: return AnyShapeStyle(.tint)
        case .color(let c): return AnyShapeStyle(c)
        }
    }
}

extension View {
    @ViewBuilder func ink(_ i: Ink) -> some View {
        if #available(macOS 12, *), !bigSur { foregroundStyle(i.style) } else { foregroundColor(i.color) }
    }
    /// A symbol with a white mark on a coloured ground.
    @ViewBuilder func ink(mark: Color, on ground: Color) -> some View {
        if #available(macOS 12, *), !bigSur { symbolRenderingMode(.palette).foregroundStyle(mark, ground) }
        else { foregroundColor(ground).background(Circle().fill(mark).padding(3)) }
    }
    func plate<S: Shape>(_ c: Color, in s: S) -> some View { background(s.fill(c)) }
    func over<V: View>(_ a: Alignment = .center, @ViewBuilder _ v: () -> V) -> some View { overlay(ZStack(alignment: a, content: v), alignment: a) }
    func under<V: View>(@ViewBuilder _ v: () -> V) -> some View { background(ZStack(content: v)) }

    // MARK: changes of text and symbols
    @ViewBuilder func fadingText() -> some View { if #available(macOS 13, *), !bigSur { contentTransition(.opacity) } else { self } }
    @ViewBuilder func rollingText(_ value: Double? = nil) -> some View {
        if #available(macOS 14, *), !bigSur, let value { contentTransition(.numericText(value: value)) }
        else if #available(macOS 13, *), !bigSur { contentTransition(.numericText()) } else { self }
    }
    @ViewBuilder func swappingSymbol() -> some View { if #available(macOS 14, *), !bigSur { contentTransition(.symbolEffect(.replace)) } else { self } }
    @ViewBuilder func bounces(on v: Bool) -> some View {
        if #available(macOS 14, *), !bigSur { symbolEffect(.bounce, value: v) } else { scaleEffect(v ? 1.1 : 1).animation(.soft(0.2), value: v) }
    }
    @ViewBuilder func steadyDigits() -> some View { if #available(macOS 12, *), !bigSur { monospacedDigit() } else { self } }
    @ViewBuilder func selectable() -> some View { if #available(macOS 12, *), !bigSur { textSelection(.enabled) } else { self } }

    // MARK: buttons
    /// The one blue button of a screen. (On Big Sur the button that Return presses is blue by itself.)
    @ViewBuilder func prominent() -> some View {
        if #available(macOS 26, *), !bigSur { buttonStyle(.glassProminent) }
        else if #available(macOS 12, *), !bigSur { buttonStyle(.borderedProminent) } else { self }
    }
    @ViewBuilder func huge() -> some View { if #available(macOS 14, *), !bigSur { controlSize(.extraLarge) } else { controlSize(.large) } }
    @ViewBuilder func circleButton() -> some View {
        if #available(macOS 14, *), !bigSur { buttonStyle(.bordered).buttonBorderShape(.circle) } else { buttonStyle(RoundButton()) }
    }

    // MARK: behaviour
    /// Work that lasts as long as the view is on the screen.
    @ViewBuilder func working(_ f: @escaping () async -> Void) -> some View { working(on: 0, f) }
    @ViewBuilder func working<T: Equatable>(on id: T, _ f: @escaping () async -> Void) -> some View {
        if #available(macOS 12, *), !bigSur { task(id: id) { await f() } } else { modifier(OldTask(id: id, f: f)) }
    }
    @ViewBuilder func changed<T: Equatable>(_ v: T, _ f: @escaping (T) -> Void) -> some View {
        if #available(macOS 14, *), !bigSur { onChange(of: v) { _, now in f(now) } } else { modifier(OldChange(v: v, f: f)) }
    }
    /// Files dropped from the Finder.
    @ViewBuilder func dropsFiles(_ over: Binding<Bool>, _ f: @escaping ([URL]) -> Bool) -> some View {
        if #available(macOS 13, *), !bigSur {
            dropDestination(for: URL.self) { urls, _ in f(urls.filter(\.isFileURL)) } isTargeted: { over.wrappedValue = $0 }
        } else {
            onDrop(of: [.fileURL], isTargeted: over) { items in
                let g = DispatchGroup(), lock = NSLock(); var got = [(Int, URL)]()
                for (n, p) in items.enumerated() where p.canLoadObject(ofClass: URL.self) {
                    g.enter()
                    _ = p.loadObject(ofClass: URL.self) { u, _ in if let u, u.isFileURL { lock.lock(); got.append((n, u)); lock.unlock() }; g.leave() }
                }
                g.notify(queue: .main) { let u = got.sorted { $0.0 < $1.0 }.map(\.1); if !u.isEmpty { _ = f(u) } }
                return !items.isEmpty
            }
        }
    }
    /// The left and right arrow keys.
    @ViewBuilder func arrowKeys(_ f: @escaping (Int) -> Void) -> some View {
        if #available(macOS 14, *), !bigSur { modifier(ArrowKeys(f: f)) } else {
            background(HStack {
                Button("") { f(-1) }.keyboardShortcut(.leftArrow, modifiers: [])
                Button("") { f(1) }.keyboardShortcut(.rightArrow, modifiers: [])
            }.opacity(0).accessibilityHidden(true))
        }
    }
    /// A question before something that cannot be undone.
    @ViewBuilder func asks(_ title: String, _ shown: Binding<Bool>, button: String, message: String, _ f: @escaping () -> Void) -> some View {
        if #available(macOS 12, *), !bigSur {
            confirmationDialog(title, isPresented: shown) {
                Button(button, role: .destructive, action: f)
                Button("Cancel", role: .cancel) {}
            } message: { Text(message) }
        } else {
            alert(isPresented: shown) { Alert(title: Text(title), message: Text(message), primaryButton: .destructive(Text(button), action: f), secondaryButton: .cancel()) }
        }
    }
    @ViewBuilder func fileDialog(_ message: String, _ button: String) -> some View {
        if #available(macOS 14, *), !bigSur { fileDialogMessage(message).fileDialogConfirmationLabel(button) } else { self }
    }
    @ViewBuilder func restsWhenItFits() -> some View { if #available(macOS 13.3, *), !bigSur { scrollBounceBehavior(.basedOnSize) } else { self } }
    @ViewBuilder func editorPlate() -> some View {
        let s = RoundedRectangle(cornerRadius: 6)
        if #available(macOS 13, *), !bigSur { scrollContentBackground(.hidden).padding(4).background(.background, in: s).overlay(s.strokeBorder(.separator)) }
        else { padding(4).background(s.fill(Color(NSColor.textBackgroundColor))).overlay(s.strokeBorder(Color(NSColor.separatorColor))) }
    }
}

extension Animation {
    static func soft(_ s: Double) -> Animation { if #available(macOS 14, *), !bigSur { return .smooth(duration: s) }; return .spring(response: s, dampingFraction: 1) }
}

extension AnyTransition {
    static func slides(from e: Edge) -> AnyTransition {
        if #available(macOS 13, *), !bigSur { return .push(from: e) }
        return .asymmetric(insertion: .move(edge: e).combined(with: .opacity), removal: .move(edge: e == .leading ? .trailing : .leading).combined(with: .opacity))
    }
}

func rest(_ seconds: Double) async { try? await Task.sleep(nanoseconds: UInt64(max(0, seconds) * 1e9)) }

/// "a, b, and c"
func listed(_ a: [String]) -> String { ListFormatter.localizedString(byJoining: a) }

/// A form in groups; before macOS 13 a plain list of its rows.
struct FormBox<C: View>: View {
    @ViewBuilder let content: () -> C
    var body: some View {
        if #available(macOS 13, *), !bigSur { Form(content: content).formStyle(.grouped) }
        else { ScrollView { VStack(alignment: .leading, spacing: 12, content: content).frame(maxWidth: .infinity, alignment: .leading).padding(24) } }
    }
}

/// A menu in such a form. Before macOS 13 the names stand below each other in a column of their own.
struct MenuRow<C: View>: View {
    let title: String; @ViewBuilder let menu: () -> C
    var body: some View {
        if #available(macOS 13, *), !bigSur { menu() } else { HStack { Text(title).frame(width: 130, alignment: .leading); menu().labelsHidden().fixedSize() } }
    }
}
/// The heading of a group, and the small text below one.
struct GroupHead: View {
    let text: String
    init(_ t: String) { text = t }
    var body: some View { if #available(macOS 13, *), !bigSur { Text(text) } else { Text(text).font(.headline).padding(.top, 8) } }
}
struct GroupFoot: View {
    let text: String
    init(_ t: String) { text = t }
    var body: some View { if #available(macOS 13, *), !bigSur { Text(text) } else { Text(text).font(.system(size: 11)).ink(.secondary) } }
}

/// A text field with a grey example in it.
struct Field: View {
    let title: String; @Binding var text: String; let example: String
    init(_ title: String, _ text: Binding<String>, _ example: String) { self.title = title; _text = text; self.example = example }
    var body: some View {
        if #available(macOS 12, *), !bigSur { TextField(title, text: $text, prompt: Text(example)) }
        else { HStack { Text(title).frame(width: 130, alignment: .leading); TextField(example, text: $text) } }
    }
}

private struct RoundButton: ButtonStyle {
    func makeBody(configuration c: Configuration) -> some View {
        c.label.padding(4).background(Circle().fill(Color.primary.opacity(c.isPressed ? 0.2 : 0.08))).contentShape(Circle())
    }
}
private struct OldTask<T: Equatable>: ViewModifier {
    let id: T; let f: () async -> Void
    @State private var job: Task<Void, Never>?
    private func start() { job?.cancel(); job = Task { await f() } }
    func body(content: Content) -> some View { content.onAppear { start() }.onDisappear { job?.cancel(); job = nil }.modifier(OldChange(v: id) { _ in start() }) }
}
private struct OldChange<T: Equatable>: ViewModifier {
    let v: T; let f: (T) -> Void
    func body(content: Content) -> some View { content.onChange(of: v, perform: f) }
}
@available(macOS 14, *) private struct ArrowKeys: ViewModifier {
    let f: (Int) -> Void
    @FocusState private var focused: Bool
    func body(content: Content) -> some View {
        content.focusable().focused($focused).focusEffectDisabled().onAppear { focused = true }
            .onKeyPress(.leftArrow) { f(-1); return .handled }.onKeyPress(.rightArrow) { f(1); return .handled }
    }
}
