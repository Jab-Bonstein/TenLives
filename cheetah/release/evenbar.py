"""How many seconds each step still takes, for bars that go through every percent at one speed.
A step is a row of parts. How long each takes on a known Mac is in step_times.json (seconds; Apple silicon and Intel apart), and on a Mac that has done
it before, in its own list. A quick speed test makes a first guess for a new Mac; every part that finishes corrects it, and the part that runs is measured by
the work it counts. The app (EvenBar.swift) turns "left" into a bar that moves steadily; nothing here ever invents progress.
Kinds of work, whose speeds differ from Mac to Mac by themselves: c one core, m all cores, d disk, n network."""
import json, os, threading, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__)); KINDS = "cmdn"
ARCH = "arm64" if os.uname().machine == "arm64" else "x86_64"


def bench(cores, seconds=0.09):
    """(one core, all cores): rounds a second of the same small job"""
    data = (b"TenLives" * 97 + bytes(range(256))) * 60
    def rounds(until):
        n = 0
        while time.perf_counter() < until: zlib.compress(data, 6); n += 1
        return n
    t = time.perf_counter(); one = rounds(t + seconds) / (time.perf_counter() - t)
    got = []; t = time.perf_counter(); T = [threading.Thread(target=lambda: got.append(rounds(t + seconds))) for _ in range(cores)]
    for x in T: x.start()
    for x in T: x.join()
    return one, sum(got) / (time.perf_counter() - t)


class Speed:
    """seconds needed here for every second in the list"""
    def __init__(self, own=None, cores=4, clock=time.monotonic):
        with open(HERE + "/step_times.json") as f: every = json.load(f); known = every[ARCH]
        self.clock = clock; self.times = known["parts"]; self.curves = every["curves"]; self.own = own; self.mine = {}; self.mine_now = {}; self.first = dict.fromkeys(KINDS, 1.0); self.running = []; self.seen = {k: [0.0, 0.0] for k in KINDS}
        try:
            with open(own) as f: self.mine = json.load(f)
        except (OSError, ValueError, TypeError): pass
        a, b = bench(cores); one, all_ = known["bench"][0] / a, known["bench"][1] / b; self.bench = [round(a, 1), round(b, 1)]
        self.first.update(c=min(20, max(0.5, one)), m=min(20, max(0.5, all_)), d=min(20, max(0.5, one)))
    def base(self, name, kind, share=1.0):
        """(seconds as listed, how sure this Mac's own speed is guessed before anything was measured, that guess)"""
        if kind != "n" and self.mine.get(name, 0) > 0: return self.mine[name], 4.0, 1.0, "again"
        return self.times.get(name, 0.3) * share, 0.8, self.first[kind], kind
    def factor(self, trust, first, key):
        """seconds here for a listed second: the guess, and more and more what was measured, also of the parts that run right now"""
        took, ref = self.seen.get(key, (0.0, 0.0))
        for p in self.running:
            if p.key == key: took += p.did; ref += p.ref
        for k, (a, b) in self.seen.items():			# the other kinds of work say a little about it too
            if k != key and "again" not in (k, key) and b > 0: f = self.first[key] / self.first[k]; took += 0.15 * a * f; ref += 0.15 * b
        return (trust * first + took) / (trust + ref)
    def expect(self, name, kind, share=1.0):
        """seconds, before it has begun"""
        b, trust, first, key = self.base(name, kind, share); return b * (first if kind == "n" and key == "n" else self.factor(trust, first, key))
    def learned(self, name, kind, took, share=1.0):
        b, _, _, key = self.base(name, kind, share)
        if kind != "n" and b >= 0.05: s = self.seen.setdefault(key, [0.0, 0.0]); s[0] += took; s[1] += b
        if kind != "n": self.mine_now[name] = round(took, 3)		# (a line and a disk are never the same the next time)
    def straight(self, name, f):
        """work counted -> time spent: many small files take longer than one big one (as recorded, every 5%)"""
        c = self.curves.get(name)
        if not c: return f
        c = [0.0] + c + [1.0]
        for i in range(1, len(c)):
            if f <= c[i]: return (i - 1 + (f - c[i - 1]) / max(1e-9, c[i] - c[i - 1])) / (len(c) - 1)
        return 1.0
    def keep(self):
        """what this Mac needed, for the next time"""
        if self.own and self.mine_now:
            with open(self.own + ".tmp", "w") as f: json.dump(dict(self.mine, **self.mine_now), f)
            os.replace(self.own + ".tmp", self.own)


class Parts:
    """the parts of one step: [(name, kind, share of the listed time)]"""
    def __init__(self, step, speed, parts):
        self.step = step; self.speed = speed; self.todo = [(f"{step}.{n}", k, *(r or (1.0,))) for n, k, *r in parts]; self.now = None; self.t0 = self.tf = self.began = speed.clock(); self.f = 0.0; self.hist = []
        self.key = None; self.did = self.ref = 0.0; self.lock = threading.RLock()		# what the running part has shown so far: seconds, listed seconds
    def part(self, name):
        with self.lock: return self._part(name)
    def _part(self, name):
        name = f"{self.step}.{name}"
        if self.now and self.now[0] == name: return False
        t = self.speed.clock(); self._end(t)
        i = next((i for i, p in enumerate(self.todo) if p[0] == name), None)
        if i is None: self.now = (name, "c", 1.0)
        else: self.now = self.todo[i]; del self.todo[:i + 1]
        self.t0 = self.tf = t; self.f = 0.0; self.hist = [(t, 0.0)]; self.key = None if self.now[1] == "n" else self.speed.base(*self.now)[3]; self.speed.running.append(self); return True
    def _end(self, t):
        if self.now: self.speed.running.remove(self); self.speed.learned(self.now[0], self.now[1], t - self.t0, self.now[2])
        self.now = None; self.did = self.ref = 0.0
    def at(self, f):
        """how much of the running part is done, by its own count"""
        with self.lock:
            if not self.now: return
            f = self.speed.straight(self.now[0], min(1.0, f))
            if f <= self.f: return
            t = self.speed.clock(); self.f = f; self.tf = t; self.hist.append((t, f)); self.did = t - self.t0; self.ref = f * self.speed.base(*self.now)[0]
            if len(self.hist) > 400: del self.hist[1::2]
    def end(self):
        with self.lock: self._end(self.speed.clock()); self.todo = []
    def left(self):
        with self.lock: return self._left() + sum(self.speed.expect(*p) for p in self.todo)
    def _left(self):
        if not self.now: return 0.0
        t = self.speed.clock(); e = t - self.t0; quiet = t - self.tf
        if self.now[1] == "n":							# a line can change: half of it is what the last ten seconds were like
            plan = self.speed.expect(*self.now)
            if self.f < 0.002 or self.tf - self.t0 < 0.15: return max(plan - e, 0.3 * e)
            did = self.tf - self.t0; pace = did / self.f; a = next((h for h in self.hist if h[0] > t - 10), self.hist[0])
            if self.f - a[1] > 0.01: pace = (pace + (t - a[0]) / (self.f - a[1])) / 2
            return max(pace * (1 - self.f) - quiet, 0.3 * quiet)
        b, trust, first, key = self.speed.base(*self.now); k = self.speed.factor(trust, first, key)
        if self.f > 0: k = (0.25 * b * k + self.did) / (0.25 * b + self.ref)		# mostly its own speed, as soon as a good part of it is done
        return max(b * k * (1 - self.f) - quiet, 0.05 * b * k * (1 - self.f), 0.25 * (quiet - b * k * (1 - self.f)))
    def sure(self):
        """a moment to see how fast it goes here, before the bar sets off"""
        e = self.speed.clock() - self.began
        if self.now and self.now[1] == "n": return e > 6 or (self.f > 0.004 and self.tf - self.t0 > 1.5)
        return bool(self.speed.mine) or e > min(0.8, 0.05 * (e + self.left()))
