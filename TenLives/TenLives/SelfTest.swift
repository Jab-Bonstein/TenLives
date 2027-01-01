import AppKit
import SwiftUI

/// TenLives -selftest: pauses, resumes and stops a harmless family of programs, without opening a window.
enum SelfTest {
    static func runIfAsked() {
        guard CommandLine.arguments.contains("-selftest") else { return }
        limitMemory(to: ProcessInfo.processInfo.environment["TL_SELFTEST_MB"].flatMap(UInt64.init) ?? 500)
        Task { @MainActor in exit(await run() ? 0 : 1) }
        RunLoop.main.run()
    }

    /// A mistake in a test must never fill the Mac's memory: ends the app when it uses more than this many MB. On a thread of its own, so it works whatever the test is doing.
    private static func limitMemory(to mb: UInt64) {
        Thread.detachNewThread {
            while true {
                var u = rusage_info_v4()
                let ok = withUnsafeMutablePointer(to: &u) { $0.withMemoryRebound(to: rusage_info_t?.self, capacity: 1) { proc_pid_rusage(getpid(), RUSAGE_INFO_V4, $0) } }
                if ok == 0, u.ri_phys_footprint > mb << 20 { print("FAILED the test used more than \(mb) MB: stopped"); fflush(stdout); _exit(2) }
                usleep(50_000)
            }
        }
    }

    /// -walk "3 start;4 pause;…": presses the buttons by itself, each one some seconds after the one before, and prints what came of it
    @MainActor static func walkIfAsked() {
        let a = CommandLine.arguments
        guard let i = a.firstIndex(of: "-walk"), i + 1 < a.count else { return }
        let steps = a[i + 1].split(separator: ";").map { $0.split(separator: " ").map(String.init) }
        Task {
            let s = Setup.shared
            for step in steps where step.count == 2 {
                // somebody clicked in a test that had come up on the screen, so: behind everything else, and it takes no clicks
                for w in NSApp.windows where !w.ignoresMouseEvents { w.ignoresMouseEvents = true; w.orderBack(nil) }
                await rest(Double(step[0]) ?? 1)
                switch step[1] {
                case "start": if let d = s.disk { s.startBuild(d) }
                case "wait": while s.build.busy { await rest(0.2) }
                case "pause": s.build.pause()
                case "resume": s.build.resume()
                case "stop": s.build.stop()
                case "tools": s.tools.install()
                case "pick": s.pickCheetah()
                case "timeline": s.go(.timeline)
                case "choose": s.go(.choose)
                case "check": if let i = s.image { s.go(.check(i)) }
                case "build": s.go(.build)
                case "issue": ReportWindow.show()
                case _ where step[1].hasPrefix("mac="): NotificationCenter.default.post(name: .init("tl-report"), object: String(step[1].dropFirst(4)).replacingOccurrences(of: "_", with: " "))
                case "watch": Stalls.start()
                case "stalls": print("longest time the app didn't answer:", Stalls.longest(), "ms")
                case _ where step[1].hasPrefix("menu="):            // menu=X,Y,…: a click there in the report window (points from its top left corner), sent to this window only; the menu closes again
                    guard let w = NSApp.windows.first(where: { $0.isVisible && $0.title == "Report an Issue" }) else { break }
                    let n = step[1].dropFirst(5).split(separator: ",").compactMap { Double($0) }
                    for k in stride(from: 0, to: n.count - 1, by: 2) {
                        let from = Date(); var opened = -0.001, items: [String] = []
                        let seen = NotificationCenter.default.addObserver(forName: NSMenu.didBeginTrackingNotification, object: nil, queue: nil) { n in
                            opened = Date().timeIntervalSince(from); guard let m = n.object as? NSMenu else { return }; items = m.items.map(\.title)
                            let t = Timer(timeInterval: 0.3, repeats: false) { _ in m.cancelTracking() }; RunLoop.main.add(t, forMode: .common)
                        }
                        for (t, c) in [(NSEvent.EventType.leftMouseDown, 1), (.leftMouseUp, 1)] {
                            if let e = NSEvent.mouseEvent(with: t, location: NSPoint(x: n[k], y: w.frame.height - n[k + 1]), modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: w.windowNumber, context: nil, eventNumber: 0, clickCount: c, pressure: 1) { w.sendEvent(e) }
                        }
                        await rest(0.6); NotificationCenter.default.removeObserver(seen)
                        print("menu open after", Int(opened * 1000), "ms:", items.joined(separator: ", "))
                    }
                case "hold":                                       // as if someone held the window or a menu for 12 seconds
                    Timer.scheduledTimer(withTimeInterval: 0.01, repeats: false) { _ in let end = Date().addingTimeInterval(12); while Date() < end { RunLoop.main.run(mode: .eventTracking, before: Date().addingTimeInterval(0.05)) }
                        MainActor.assumeIsolated { print("held: the app knows", s.build.stages.steps.map { $0.state }.joined(separator: " ")); print("held: written is   ", PipelineProgress(file: Kit.url("build/release-progress.json"))?.steps.map { $0.state }.joined(separator: " ") ?? "?") } }
                case "compare": NotificationCenter.default.post(name: .init("tl-compare"), object: nil)
                case "ask": NotificationCenter.default.post(name: .init("tl-ask"), object: nil)
                case let k where k.hasPrefix("shot-"):                      // a picture of its own front window
                    let w = NSApp.windows.last { $0.isVisible && $0.title.hasPrefix("Report") } ?? NSApp.windows.first { $0.isVisible && $0.canBecomeMain }.map { $0.attachedSheet ?? $0 }
                    let p = Process(); p.executableURL = URL(fileURLWithPath: "/usr/sbin/screencapture"); p.arguments = ["-x", "-o", "-l\(w?.windowNumber ?? 0)", (ProcessInfo.processInfo.environment["TL_SHOTS"] ?? "/tmp") + "/" + k.dropFirst(5) + ".png"]
                    try? FileManager.default.removeItem(atPath: p.arguments!.last!)
                    if w == nil { print("no window:", NSApp.windows.map { "\(type(of: $0)) visible \($0.isVisible) small \($0.isMiniaturized) hidden \(NSApp.isHidden) \($0.frame)" }) }
                    try? p.run(); while p.isRunning { await rest(0.05) }         // the window goes on meanwhile
                    if !FileManager.default.fileExists(atPath: p.arguments!.last!), let v = w?.contentView?.superview ?? w?.contentView, let r = v.bitmapImageRepForCachingDisplay(in: v.bounds) {     // covered or on another desktop: it draws itself
                        v.cacheDisplay(in: v.bounds, to: r); try? r.representation(using: .png, properties: [:])?.write(to: URL(fileURLWithPath: p.arguments!.last!))
                    }
                case "type": s.go(.diskType)
                case "disk": s.go(.disk)
                case "apps": s.go(.apps)
                case "stage": if await s.apps.stage(room: s.roomForApps) { s.goBuild() }
                case "report":                                              // the details card of every checked app, as a picture
                    let cards = HStack(alignment: .top, spacing: 10) { ForEach(s.apps.items.filter { $0.report != nil }.prefix(3)) { ReportCard(name: $0.name, report: $0.report!) } }
                    guard #available(macOS 13, *) else { break }
                    let r = ImageRenderer(content: cards.background(Color.white)); r.scale = 2
                    if let t = r.nsImage?.tiffRepresentation { try? NSBitmapImageRep(data: t)?.representation(using: .png, properties: [:])?.write(to: Kit.url("build/report.png")) }
                case "disks": for d in await Task.detached(operation: { ExternalDisk.list() }).value { print(d.id, d.name, d.sizeText, d.contents, separator: " | ") }
                case "ready": s.go(.ready)
                case "welcome": s.go(.welcome, back: true)
                case "update": Updater.shared.update()
                case "later": Updater.shared.later()
                case "cancel": Updater.shared.cancel()
                case "updates": let u = Updater.shared; print("update: shown \(u.showing), \(u.state), found \(u.found?.version ?? "none"), \(u.pace.percent)%, \(u.shownBytes) bytes")
                case "back": s.back()
                case "quit": AppDelegate.sure = true; RunLoop.main.perform { NSApp.terminate(nil) }      // from the run loop, like the menu
                case let k where k.hasPrefix("cmd-"):                       // Command and a key, to its own window only
                    let w = NSApp.windows.first { $0.isVisible && $0.canBecomeMain }
                    let e = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: .command, timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: w?.windowNumber ?? 0,
                                             context: nil, characters: String(k.last!), charactersIgnoringModifiers: String(k.last!), isARepeat: false, keyCode: 0)
                    print("pressed", k, e.map { w?.performKeyEquivalent(with: $0) ?? false } ?? false, "sheets", w?.sheets.count ?? 0)
                default: break
                }
                await rest(0.6)
                print(step[1], "->", s.screen, s.build.state, "programs", ProcessTree.all().filter { arguments(of: $0.pid).contains(Kit.root.path) && $0.pid != getpid() }.count,
                      s.build.lastLines.last ?? "")
                fflush(stdout)
            }
        }
    }

    /// a script like the build: a helper in its own session, one that ignores "please end", one whose parent has already gone, and a tidy ending
    private static let script = """
    import json, os, signal, subprocess, sys, time
    d = sys.argv[1]; beat = "import os,signal,sys,time\\nif sys.argv[2] == 'deaf': signal.signal(signal.SIGTERM, signal.SIG_IGN)\\nn = 0\\nwhile 1:\\n n += 1; open(sys.argv[1] + '~', 'w').write(str(n)); os.replace(sys.argv[1] + '~', sys.argv[1]); time.sleep(0.05)"
    if sys.argv[2] == "fail": raise SystemExit("it broke")
    if sys.argv[2] == "fine": json.dump({"overall": 1, "message": "ready", "done": True, "steps": []}, open(d + "/stages.json", "w")); raise SystemExit(0)
    P = [subprocess.Popen([sys.executable, "-c", beat, d + "/own", "x"], start_new_session=True), subprocess.Popen([sys.executable, "-c", beat, d + "/deaf", "deaf"]),
         subprocess.Popen(["/bin/sh", "-c", '"$1" -c "$2" "$3" x & sleep 2.5', "sh", sys.executable, beat, d + "/orphan"])]
    def bye(*_): time.sleep(1); json.dump({"overall": 0.5, "message": "tidied", "steps": []}, open(d + "/stages.json", "w")); raise SystemExit(143)
    signal.signal(signal.SIGTERM, bye); n = 0
    while 1: n += 1; open(d + "/main~", "w").write(str(n)); os.replace(d + "/main~", d + "/main"); time.sleep(0.05)
    """

    @MainActor private static func run() async -> Bool {
        let d = FileManager.default.temporaryDirectory.appendingPathComponent("tenlives-selftest-\(getpid())")
        try? FileManager.default.createDirectory(at: d, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: d) }
        let file = d.appendingPathComponent("test.py")
        try? script.write(to: file, atomically: true, encoding: .utf8)
        var all = true
        func check(_ what: String, _ ok: Bool) { print(ok ? "ok    " : "FAILED", what); all = all && ok }
        func beats() -> [Int] {
            ["main", "own", "deaf", "orphan"].map { Int((try? String(contentsOf: d.appendingPathComponent($0), encoding: .utf8)) ?? "") ?? -1 }
        }
        func family() -> Int { ProcessTree.all().filter { arguments(of: $0.pid).contains(d.path) }.count }

        let r = ScriptRunner(stagesFile: d.appendingPathComponent("stages.json"))
        for round in ["while running", "while paused"] {
            r.start("/usr/bin/python3", ["-I", file.path, d.path, "work"])
            await rest(4)                                                   // by now the shell has ended and left its child behind
            let a = beats(); await rest(0.6); let b = beats()
            check("four programs work (\(round))", zip(a, b).allSatisfy { $0 >= 0 && $1 > $0 } && family() == 4)
            r.pause(); await rest(0.4)
            let c = beats(); await rest(1.2)
            check("pause: all four stand still", beats() == c && r.state == .paused)
            r.resume(); await rest(0.6)
            check("resume: all four go on", zip(c, beats()).allSatisfy { $1 > $0 } && r.state == .running)
            if round == "while paused" { r.pause() }
            let t = Date()
            await r.stopAndWait()
            check(String(format: "stop %@: nothing left, script tidied up (%.1f s)", round, Date().timeIntervalSince(t)),
                  family() == 0 && r.state == .stopped && r.stages.message == "tidied" && ScriptRunner.active.isEmpty)
        }
        r.start("/usr/bin/python3", ["-I", file.path, d.path, "fail"]); while r.busy { await rest(0.1) }
        await rest(0.2)
        check("a script that breaks: failed, with its words", r.state == .failed && r.lastLines.last == "it broke")
        r.start("/usr/bin/python3", ["-I", file.path, d.path, "fine"]); while r.busy { await rest(0.1) }
        check("a script that ends well: done", r.state == .succeeded && r.stages.done)
        return all
    }

    private static func arguments(of pid: pid_t) -> String {
        var mib: [Int32] = [CTL_KERN, KERN_PROCARGS2, pid], size = 0
        guard sysctl(&mib, 3, nil, &size, nil, 0) == 0, size > 0 else { return "" }
        var b = [UInt8](repeating: 0, count: size)
        guard sysctl(&mib, 3, &b, &size, nil, 0) == 0 else { return "" }
        return String(decoding: b.prefix(size), as: UTF8.self)
    }
}

/// How long the main thread didn't answer at worst (a beachball needs a few seconds of that).
enum Stalls {
    private static let lock = NSLock(); private static var worst = 0.0, on = false
    static func start() {
        lock.lock(); worst = 0; let was = on; on = true; lock.unlock(); if was { return }
        Thread.detachNewThread {
            while true {
                let s = DispatchSemaphore(value: 0), t = ProcessInfo.processInfo.systemUptime
                DispatchQueue.main.async { s.signal() }; s.wait()
                lock.lock(); worst = max(worst, ProcessInfo.processInfo.systemUptime - t); lock.unlock(); usleep(5000)
            }
        }
    }
    static func longest() -> Int { lock.lock(); defer { lock.unlock() }; return Int(worst * 1000) }
}
