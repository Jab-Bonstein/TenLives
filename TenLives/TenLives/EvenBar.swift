import SwiftUI

/// A bar that goes through every percent from 1 to 100, each one as long as the others. It can only do that by knowing
/// how long the work will take: the scripts say how many seconds are left (cheetah/release/evenbar.py), and the bar sets off at the one speed that
/// brings it to the end just after the work. Work that is finished sooner doesn't make it jump; it walks on. Only when the work turns out to take
/// much longer than anyone could know (a slow line, a busy Mac) does it get slower, gently, because a full bar with work left would be a lie.
struct EvenPace {
    private(set) var shown = 0.0            // 0 to 1
    private(set) var speed = 0.0            // of the whole bar, a second
    var least = 2.5                         // seconds: the shortest time for a whole bar, or nobody could see its 100 numbers
    var full: Bool { shown >= 1 }
    /// 1 to 100, every number for as long as the others; 0 before it sets off
    var percent: Int { full ? 100 : speed == 0 ? 0 : min(100, Int(shown * 100) + 1) }
    var rest: Double { full ? 0 : speed > 0 ? (1 - shown) / speed : 1e9 }

    /// `left`: seconds of work left, nil while nobody knows. `spare`: how much later than the work the bar may arrive (a share, and seconds at most).
    mutating func move(by dt: Double, left: Double?, done: Bool, spare: (Double, Double), limit: Double = 0) {
        if let left = done ? 0 : left {
            let goal = max(left + min(left * spare.0, spare.1) + (done ? 0 : 0.2), (1 - shown) * least)          // when it should be full
            let straight = (1 - shown) / max(goal, 0.01)
            if speed == 0 { speed = straight }
            else if rest < left * 1.05 { speed += (straight - speed) * min(1, dt / max(0.4, left * 0.1)) }           // it would be there before the work is
            else if rest > max(goal, limit) * 1.1 + 0.3 { speed += ((1 - shown) / max(goal, limit) - speed) * min(1, dt / max(0.4, rest * 0.2)) }    // everything would have to wait for it
        }
        shown += min(dt >= 0.5 ? 1 : 0.01, speed * dt)                  // no number is left out when the Mac is too busy to draw (longer than that, nothing was drawn at all: asleep)
        if done { if shown > 0.99999 { shown = 1 } } else { shown = min(shown, 0.9899) }
        shown = min(1, shown)
    }
    static let finished: EvenPace = { var p = EvenPace(); p.shown = 1; p.speed = 1; return p }()
}

/// All bars of one run. A step's bar sets off when the bars before it are full, so the list is worked through from top to bottom; the download has a row of
/// its own beside the others, and the last steps wait for all.
struct BarBoard {
    struct Row: Equatable { var state = "waiting", lane = "main", kept = false, left: Double? }
    private(set) var rows: [Row] = []
    private(set) var paces: [EvenPace] = []
    private(set) var states: [String] = []          // as shown: waiting, active, done, failed
    private(set) var total = EvenPace()

    var finished: Bool { !rows.isEmpty && total.full && states.allSatisfy { $0 == "done" } }

    /// the scripts' newest words
    mutating func hear(_ new: [Row]) {
        if new.count != rows.count { paces = new.map { $0.kept ? .finished : EvenPace() }; states = new.map { $0.kept ? "done" : "waiting" }; total = EvenPace(); total.least = 3 }
        for i in new.indices where new[i].kept && states[i] == "waiting" { states[i] = "done"; paces[i] = .finished }
        rows = new
    }

    mutating func settle() { for i in rows.indices { states[i] = rows[i].state; if states[i] == "done" { paces[i] = .finished } } }

    /// Time goes on by dt seconds. `remaining`: what the script says everything together still takes. `ended`: the script is through.
    mutating func move(by dt: Double, remaining: Double?, ended: Bool) {
        for i in rows.indices where states[i] != "done" {
            let r = rows[i]
            if r.state == "failed" { states[i] = "failed"; continue }
            guard r.state != "waiting" else { states[i] = "waiting"; continue }             // (stopped: it starts over next time)
            let before = rows.indices.contains { j in j < i && states[j] != "done" && (rows[j].lane == r.lane || r.lane == "last") }
            guard !before else { continue }
            states[i] = "active"
            // how long this bar may still take before it holds everything up: the bars after it need their time too
            let after = rows.indices.reduce(0.0) { $0 + ($1 > i && states[$1] != "done" && (rows[$1].lane == r.lane || rows[$1].lane == "last") ? paces[$1].least * 1.3 : 0) }
            paces[i].move(by: dt, left: r.left, done: r.state == "done", spare: r.lane == "net" ? (0.25, 4) : r.lane == "last" ? (0.08, 1) : (0.25, 3), limit: (ended ? 0 : remaining ?? 1e6) + 1 - after)
            if paces[i].full { states[i] = "done" }
            if let l = r.left, l > 0.5 { rows[i].left = l - dt }             // until the script says something new
        }
        // the bars that still have to fill, one after the other; a few seconds at most once the work is over
        var tail = 0.0
        for i in rows.indices where states[i] != "done" && rows[i].state == "done" { tail += states[i] == "active" ? paces[i].rest : paces[i].least }
        for i in rows.indices where states[i] == "active" && rows[i].state == "active" && paces[i].speed > 0 && rows[i].lane == "last" { tail = max(tail, paces[i].rest) }
        let left: Double? = ended ? tail : remaining.map { max($0, tail) }
        total.move(by: dt, left: left, done: ended && states.allSatisfy { $0 == "done" }, spare: (0.04, 2))
    }
}

/// Moves the bars of a run. Only the bars and their numbers listen to it, and only when there is something new to see (half a point, or another number).
@MainActor
final class BarClock: ObservableObject {
    @Published private(set) var board = BarBoard()
    var onStates: ([String]) -> Void = { _ in }
    var going: () -> Bool = { true }                // false: everything stands still where it is
    var remaining: Double?
    var ended = false

    private var live = BarBoard(), timer: Timer?, last = 0.0
    private var written: [String: Int] = [:]

    func start() {
        stop(); live = BarBoard(); board = live; remaining = nil; ended = false; written = [:]; last = ProcessInfo.processInfo.systemUptime
        let t = Timer(timeInterval: 1.0 / 60, repeats: true) { [weak self] _ in MainActor.assumeIsolated { self?.tick() } }
        t.tolerance = 0.002; RunLoop.main.add(t, forMode: .common); timer = t
    }
    func stop() { timer?.invalidate(); timer = nil }
    /// stopped or failed: the list says what is really finished
    func settle() { live.settle(); board = live; onStates(live.states) }
    func hear(_ rows: [BarBoard.Row]) { let was = live.states; live.hear(rows); if was != live.states { onStates(live.states) } }
    var finished: Bool { live.rows.isEmpty || live.finished }

    private func tick() {
        let now = ProcessInfo.processInfo.systemUptime, dt = min(0.5, now - last); last = now
        guard going() else { return }
        if let r = remaining, r > 0.5 { remaining = r - dt }
        let was = live.states
        live.move(by: dt, remaining: remaining, ended: ended)
        func new(_ a: EvenPace, _ b: EvenPace) -> Bool { a.percent != b.percent || a.full != b.full || abs(a.shown - b.shown) > 0.0008 }
        if live.states != board.states || new(live.total, board.total) || zip(live.paces, board.paces).contains(where: { new($0, $1) }) { board = live }
        if live.states != was { onStates(live.states) }
        if BarDiary.file != nil { for (n, p) in live.paces.enumerated().map({ ("\($0)", $1) }) + [("total", live.total)] { BarDiary.note(n, p, &written) } }
    }
}

/// For the tests (TL_BARS=file): when every number appeared.
enum BarDiary {
    static let file = ProcessInfo.processInfo.environment["TL_BARS"]
    static func note(_ name: String, _ p: EvenPace, _ written: inout [String: Int]) {
        guard let file, written[name] != p.percent else { return }
        written[name] = p.percent; let l = String(format: "%.3f\t%@\t%d\n", ProcessInfo.processInfo.systemUptime, name, p.percent)
        if let h = FileHandle(forWritingAtPath: file) { h.seekToEndOfFile(); h.write(Data(l.utf8)); try? h.close() } else { try? l.write(toFile: file, atomically: false, encoding: .utf8) }
    }
}
