import Darwin
import Foundation

/// A program and everything it started. The build is a tree of programs (python, clang, the translator's workers, hdiutil, sudo);
/// a signal to the first one alone leaves the others running, so Pause and Stop work on the whole family.
struct ProcessTree {
    struct Member: Hashable {
        let pid: pid_t
        let parent: pid_t
        let uid: uid_t
        let started: Int64          // microseconds; the same number can be another program later

        static func == (a: Member, b: Member) -> Bool { a.pid == b.pid && a.started == b.started }
        func hash(into h: inout Hasher) { h.combine(pid); h.combine(started) }
    }

    let root: Member
    /// everyone seen so far: a program whose parent has ended belongs to launchd, but is still ours
    private(set) var seen: Set<Member>

    init?(pid: pid_t) {
        guard let r = Self.all().first(where: { $0.pid == pid }) else { return nil }
        root = r
        seen = [r]
    }

    /// Looks again who is running; returns the ones alive now, the first program first.
    @discardableResult
    mutating func update() -> [Member] {
        let now = Self.all()
        let alive = Set(now)
        var family = seen.intersection(alive)
        var pids = Set(family.map(\.pid))
        var grew = true
        while grew {
            grew = false
            for m in now where pids.contains(m.parent) && !family.contains(m) {
                // a parent's number may have been given to a new program: a child is never older than its parent
                guard let p = family.first(where: { $0.pid == m.parent }), m.started >= p.started else { continue }
                family.insert(m); pids.insert(m.pid); grew = true
            }
        }
        seen = family
        return family.sorted { ($0 != root ? 1 : 0, $0.started) < ($1 != root ? 1 : 0, $1.started) }
    }

    /// Programs run through sudo belong to root: only sudo may signal them.
    static func send(_ signal: Int32, to members: [Member]) {
        let me = getuid()
        for m in members where m.uid == me { kill(m.pid, signal) }
        let roots = members.filter { $0.uid != me }.map { String($0.pid) }
        guard !roots.isEmpty else { return }
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/sudo")
        p.arguments = ["-n", "/bin/kill", "-\(signal)"] + roots
        p.standardInput = FileHandle.nullDevice
        p.standardOutput = FileHandle.nullDevice
        p.standardError = FileHandle.nullDevice
        if (try? p.run()) != nil { p.waitUntilExit() }
    }

    /// Everything running on this Mac, from the kernel's own table.
    static func all() -> [Member] {
        var mib: [Int32] = [CTL_KERN, KERN_PROC, KERN_PROC_ALL]
        var size = 0
        for _ in 0..<5 {
            guard sysctl(&mib, 3, nil, &size, nil, 0) == 0 else { return [] }
            size += size / 8                                            // some may start in between
            var list = [kinfo_proc](repeating: kinfo_proc(), count: size / MemoryLayout<kinfo_proc>.stride)
            size = list.count * MemoryLayout<kinfo_proc>.stride
            guard sysctl(&mib, 3, &list, &size, nil, 0) == 0 else { if errno == ENOMEM { continue }; return [] }
            return list.prefix(size / MemoryLayout<kinfo_proc>.stride).compactMap { k in
                guard k.kp_proc.p_pid > 1, k.kp_proc.p_stat != 5 else { return nil }      // 5: ended, waiting to be collected
                let t = k.kp_proc.p_un.__p_starttime
                return Member(pid: k.kp_proc.p_pid, parent: k.kp_eproc.e_ppid, uid: k.kp_eproc.e_ucred.cr_uid,
                              started: Int64(t.tv_sec) * 1_000_000 + Int64(t.tv_usec))
            }
        }
        return []
    }
}
