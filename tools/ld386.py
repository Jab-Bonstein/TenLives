#!/usr/bin/env python3
"""ld386: static linker for i386 Mach-O objects (modern Xcode can no longer link i386).

Produces a static MH_EXECUTE with LC_UNIXTHREAD. Used for two things:
  * recompiled Panther userland (static, __PAGEZERO, base 0xB0000000)
  * the Panther xnu-517 i386 kernel (no __PAGEZERO, __TEXT at 0x100000, entry _pstart,
    extra segments such as __KLD/__PRELINK, full symbol table in __LINKEDIT for kext linking)

Inputs may be objects or BSD archives (all archive members are force-loaded, matching how
the xnu build uses `ld -r` component objects). Relocations supported: GENERIC_RELOC_VANILLA
(absolute/pc-relative, extern/section, plain/scattered), SECTDIFF/LOCAL_SECTDIFF + PAIR.

usage: ld386.py -o out [--base ADDR] [--entry SYM] [--no-pagezero] [--symtab]
                [--sectcreate SEG SECT FILE]... inputs...
"""
import argparse, os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import arlib  # noqa: E402

MH_MAGIC, CPU_TYPE_I386, CPU_SUBTYPE_I386_ALL = 0xFEEDFACE, 7, 3
LC_SEGMENT, LC_SYMTAB, LC_UNIXTHREAD = 0x1, 0x2, 0x5
N_STAB, N_PEXT, N_TYPE, N_EXT = 0xE0, 0x10, 0x0E, 0x01
N_UNDF, N_ABS, N_SECT, N_INDR = 0x0, 0x2, 0xE, 0xA
N_WEAK_DEF = 0x0080
R_SCATTERED = 0x80000000
GENERIC_RELOC_VANILLA, GENERIC_RELOC_PAIR, GENERIC_RELOC_SECTDIFF, GENERIC_RELOC_LOCAL_SECTDIFF = 0, 1, 2, 4
S_ZEROFILL, S_COALESCED = 0x1, 0xB
PAGE = 0x1000


class Sect:
    def __init__(self, obj, idx, raw):
        (sn, sg, self.addr, self.size, self.offset, self.align, self.reloff, self.nreloc,
         self.flags, _, _) = struct.unpack("<16s16s9I", raw)
        self.sectname, self.segname = sn.rstrip(b"\0").decode(), sg.rstrip(b"\0").decode()
        self.obj, self.idx = obj, idx
        self.zerofill = (self.flags & 0xFF) == S_ZEROFILL
        self.data = bytearray(self.size) if self.zerofill else bytearray(obj.data[self.offset:self.offset + self.size])
        self.newaddr = None


class Obj:
    def __init__(self, name, data, group=None):
        self.path, self.data, self.group = name, data, group
        magic, cpu, _, ftype, ncmds, _, _ = struct.unpack("<7I", data[:28])
        if magic != MH_MAGIC or cpu != CPU_TYPE_I386:
            raise SystemExit(f"ld386: {name}: not an i386 Mach-O object")
        self.sects, self.syms = [], []
        off = 28
        for _ in range(ncmds):
            cmd, size = struct.unpack("<II", data[off:off + 8])
            if cmd == LC_SEGMENT:
                nsects = struct.unpack("<I", data[off + 48:off + 52])[0]
                for i in range(nsects):
                    self.sects.append(Sect(self, len(self.sects) + 1, data[off + 56 + 68 * i: off + 124 + 68 * i]))
            elif cmd == LC_SYMTAB:
                symoff, nsyms, stroff, strsize = struct.unpack("<4I", data[off + 8:off + 24])
                for i in range(nsyms):
                    strx, typ, sect, desc, value = struct.unpack("<IBBhI", data[symoff + 12 * i:symoff + 12 * i + 12])
                    end = data.index(b"\0", stroff + strx)
                    self.syms.append([data[stroff + strx:end].decode("latin-1"), typ, sect, desc & 0xFFFF, value])
            off += size

    def sect_for_addr(self, a):
        # Prefer a non-empty section that really contains the address: an empty section can
        # share its start address with the next one (e.g. empty .data followed by .lcomm bss).
        for s in self.sects:
            if s.size and s.addr <= a < s.addr + s.size:
                return s
        for s in self.sects:   # address one past the end of a section (e.g. `end` labels)
            if s.size and a == s.addr + s.size:
                return s
        for s in self.sects:
            if s.addr == a:
                return s
        return None


def load_inputs(paths):
    objs = []
    for p in paths:
        for name, data in arlib.read_members(p):
            if data[:4] == struct.pack("<I", MH_MAGIC):
                ar = arlib.is_archive(p)
                objs.append(Obj(f"{p}({name})" if ar else p, data, group=p if ar else None))
    return objs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", required=True)
    ap.add_argument("--base", default="0xB0000000")
    ap.add_argument("--entry", default="start")
    ap.add_argument("--no-pagezero", action="store_true")
    ap.add_argument("--symtab", action="store_true")
    ap.add_argument("--flat", action="store_true", help="raw image: code at --base, no Mach-O header (machOconv-style)")
    ap.add_argument("--segalign", default="0x1000")
    ap.add_argument("--gcc3-ctors", action="store_true", help="name __mod_init_func/__mod_term_func as __constructor/__destructor (xnu-517 convention)")
    ap.add_argument("--allow-multiple", action="store_true", help="keep the first definition of a duplicate symbol (classic Darwin ld behaviour), warn")
    ap.add_argument("--thread-flavor", type=int, default=1, help="LC_UNIXTHREAD flavor: 1 = i386_THREAD_STATE (10.4+); -1 = the same struct under xnu-124 (Mac OS X 10.0)")
    ap.add_argument("--sectcreate", nargs=3, action="append", default=[], metavar=("SEG", "SECT", "FILE"))
    # prelinked shared libraries (tools/recomp/shared/prelink_shared.py)
    ap.add_argument("--defsyms", action="append", default=[], help="file of '<hex addr> <symbol>' lines: absolute definitions")
    ap.add_argument("--raw-segment", nargs=4, action="append", default=[], metavar=("NAME", "VMADDR", "VMSIZE", "FILE"),
                    help="extra segment mapped at VMADDR with FILE's bytes (a prelinked library)")
    ap.add_argument("--header-pages", type=int, default=1, help="pages reserved for the Mach-O header + load commands")
    ap.add_argument("--rt-funcs", nargs=2, metavar=("OWN", "FRAGMENTS"),
                    help="build the runtime's rt_funcs/rt_nfuncs table here: OWN = '<hex ppc addr> <symbol>' lines, "
                         "FRAGMENTS = file listing binary (ppc addr, fn) tables of prelinked libraries")
    ap.add_argument("--allow-undefined", action="store_true", help="undefined symbols resolve to 0 (size pass)")
    ap.add_argument("inputs", nargs="+")
    a = ap.parse_args()
    base = int(a.base, 0)
    objs = load_inputs(a.inputs)
    absdefs = {}
    for f in a.defsyms:
        with open(f) as fh:
            for line in fh:
                v, n = line.split()
                absdefs[n] = int(v, 16)
    rt_own, rt_frags = [], []
    if a.rt_funcs:
        with open(a.rt_funcs[0]) as fh:
            rt_own = [(int(v, 16), n) for v, n in (l.split() for l in fh if l.strip())]
        with open(a.rt_funcs[1]) as fh:
            rt_frags = [open(p.strip(), "rb").read() for p in fh if p.strip()]
        n_entries = len(rt_own) + sum(len(b) // 8 for b in rt_frags)
        a.sectcreate.append(("__DATA", "__rtfuncs", None))
    PAGES = a.header_pages

    # ---- symbol resolution: strong definitions win, weak/coalesced pick the first.
    # Objects whose code lives in the __KLD segment (cctools libkld, run through `nmedit -p`
    # in Apple's build) export their symbols only to members of the same component archive.
    private = {}   # group -> {name: (obj, idx)}
    for o in objs:
        if o.group and o.sects and all(s.segname == "__KLD" for s in o.sects):
            for idx, (name, typ, sect, desc, value) in enumerate(o.syms):
                if not (typ & N_STAB) and (typ & N_TYPE) == N_SECT and (typ & N_EXT):
                    private.setdefault(o.group, {}).setdefault(name, (o, idx))
            o.private = True
        else:
            o.private = False
    defined, weak, dups = {}, {}, []
    for o in objs:
        if o.private:
            continue
        for idx, (name, typ, sect, desc, value) in enumerate(o.syms):
            if typ & N_STAB or (typ & N_TYPE) != N_SECT or not (typ & N_EXT):
                continue
            s = o.sects[sect - 1]
            is_weak = bool(desc & N_WEAK_DEF) or (s.flags & 0xFF) == S_COALESCED
            if is_weak:
                weak.setdefault(name, (o, idx))
            elif name in defined:
                dups.append(f"{name}: {defined[name][0].path} and {o.path}")
            else:
                defined[name] = (o, idx)
    for name, v in weak.items():
        defined.setdefault(name, v)
    if dups:
        if a.allow_multiple:
            print(f"ld386: warning: {len(dups)} multiply defined symbols, first definition used:\n  " + "\n  ".join(d.split(":")[0] for d in dups), file=sys.stderr)
        else:
            print("ld386: duplicate symbols:\n  " + "\n  ".join(dups[:40]), file=sys.stderr)
            raise SystemExit(1)
    commons = {}
    for o in objs:
        for name, typ, sect, desc, value in o.syms:
            if (typ & N_TYPE) == N_UNDF and (typ & N_EXT) and value and name not in defined:
                commons[name] = max(commons.get(name, 0), value)

    # ---- layout: __TEXT, __DATA, other segments in first-seen order; __LINKEDIT last
    seg_order = ["__TEXT", "__DATA"]
    groups = {}
    for o in objs:
        for s in o.sects:
            if s.segname in ("__DWARF", "__LD") or (s.segname, s.sectname) == ("__TEXT", "__eh_frame"):
                continue
            if s.segname not in seg_order:
                seg_order.append(s.segname)
            sn = s.sectname
            if a.gcc3_ctors:
                sn = {"__mod_init_func": "__constructor", "__mod_term_func": "__destructor"}.get(sn, sn)
            groups.setdefault((s.segname, sn), []).append(s)
    created = {}
    for seg, sect, f in a.sectcreate:
        if seg not in seg_order:
            seg_order.append(seg)
        # __rtfuncs: count word + table, filled in once symbols have addresses
        created[(seg, sect)] = bytearray(8 + 8 * n_entries) if f is None else open(f, "rb").read()

    out_sections, seg_layout = [], []
    segalign = int(a.segalign, 0)
    addr = base if a.flat else base + PAGE * PAGES  # first page(s) of __TEXT hold the Mach header + load commands
    common_addr = {}
    for segname in seg_order:
        seg_start = base if segname == "__TEXT" else addr
        keys = sorted([k for k in groups if k[0] == segname],
                      key=lambda k: (groups[k][0].zerofill, k[1] != "__text", k[1]))
        blobs = [(sect, blob) for (seg, sect), blob in created.items() if seg == segname]
        for key in keys + [None]:
            if blobs and (key is None or groups[key][0].zerofill):	# in front of the zero-filled sections: these are then the segment's end and not stored (1.1 GB of zeros in 649 programs, Dec 25)
                for sect, blob in blobs:
                    addr = (addr + 15) & ~15
                    out_sections.append([segname, sect, addr, len(blob), False, [], blob])
                    addr += len(blob)
                blobs = []
            if key is None:
                break
            sl = groups[key]
            al = max(1 << s.align for s in sl)
            addr = (addr + al - 1) & ~(al - 1)
            start = addr
            for s in sl:
                sa = 1 << s.align
                addr = (addr + sa - 1) & ~(sa - 1)
                s.newaddr = addr
                addr += s.size
            out_sections.append([segname, key[1], start, addr - start, sl[0].zerofill, sl, None])
        if segname == "__DATA" and commons:
            addr = (addr + 15) & ~15
            start = addr
            for name, size in sorted(commons.items()):
                addr = (addr + 15) & ~15
                common_addr[name] = addr
                addr += size
            out_sections.append(["__DATA", "__common", start, addr - start, True, [], None])
        al = segalign if a.flat else PAGE
        addr = (addr + al - 1) & ~(al - 1)
        seg_layout.append([segname, seg_start, max(addr - seg_start, 0)])

    def seg_end(name):
        for n, vm, size in seg_layout:
            if n == name:
                return vm + size
        return 0

    synthetic = {"__mh_execute_header": base, "_etext": seg_end("__TEXT"), "_edata": seg_end("__DATA"),
                 "_end": max(vm + size for _, vm, size in seg_layout)}
    # classic cctools ld section boundary symbols: <seg><sect>__begin / __end (e.g. __DATA__bss__begin)
    for sg, sn, start, ssize, zf, sl, blob in out_sections:
        synthetic.setdefault(f"{sg}{sn}__begin", start)
        synthetic.setdefault(f"{sg}{sn}__end", start + ssize)
    for sg in seg_order:   # absent sections: empty range at the segment end
        for sn in ("__bss", "__common", "__data", "__const"):
            e = seg_end(sg)
            synthetic.setdefault(f"{sg}{sn}__begin", e)
            synthetic.setdefault(f"{sg}{sn}__end", e)
    rt_sec = next((x for x in out_sections if (x[0], x[1]) == ("__DATA", "__rtfuncs")), None)
    if rt_sec:
        synthetic["_rt_nfuncs"] = rt_sec[2]
        synthetic["_rt_funcs"] = rt_sec[2] + 8

    def addr_of_def(o, idx):
        name, typ, sect, desc, value = o.syms[idx]
        s = o.sects[sect - 1]
        return s.newaddr + (value - s.addr)

    undefined = set()

    def sym_addr(o, idx):
        name, typ, sect, desc, value = o.syms[idx]
        t = typ & N_TYPE
        if t == N_SECT:
            if (typ & N_EXT) and not o.private and name in defined:  # coalesced: use the chosen copy
                return addr_of_def(*defined[name])
            return addr_of_def(o, idx)
        if t == N_ABS:
            return value
        if o.group in private and name in private[o.group]:
            return addr_of_def(*private[o.group][name])
        if name in defined:
            return addr_of_def(*defined[name])
        if name in common_addr:
            return common_addr[name]
        if name in synthetic:
            return synthetic[name]
        if name in absdefs:
            return absdefs[name]
        if not a.allow_undefined:
            undefined.add((name, o.path))
        return 0

    def sect_delta(o, oldaddr):
        s = o.sect_for_addr(oldaddr)
        if s is None or s.newaddr is None:
            raise SystemExit(f"ld386: {o.path}: reference to address {oldaddr:#x} outside a linked section")
        return s.newaddr - s.addr

    # ---- relocate
    for o in objs:
        for s in o.sects:
            if s.newaddr is None or not s.nreloc:
                continue
            relocs = [struct.unpack("<II", o.data[s.reloff + 8 * i:s.reloff + 8 * i + 8]) for i in range(s.nreloc)]
            i = 0
            while i < len(relocs):
                w0, w1 = relocs[i]
                i += 1
                if w0 & R_SCATTERED:
                    r_address = w0 & 0xFFFFFF
                    r_type = (w0 >> 24) & 0xF
                    r_length = (w0 >> 28) & 3
                    r_pcrel = (w0 >> 30) & 1
                    r_value = w1
                    if r_type == GENERIC_RELOC_PAIR:
                        continue
                    fmt = {2: "<i", 1: "<h", 0: "<b"}[r_length]
                    cur = struct.unpack_from(fmt, s.data, r_address)[0]
                    if r_type in (GENERIC_RELOC_SECTDIFF, GENERIC_RELOC_LOCAL_SECTDIFF):
                        _, b_value = relocs[i]
                        i += 1
                        new = cur + sect_delta(o, r_value) - sect_delta(o, b_value)
                    else:
                        new = cur + sect_delta(o, r_value)
                        if r_pcrel:
                            new -= s.newaddr - s.addr
                    mask = {2: 0xFFFFFFFF, 1: 0xFFFF, 0: 0xFF}[r_length]
                    struct.pack_into(fmt.upper().replace("<I", "<I"), s.data, r_address, new & mask) if False else \
                        struct.pack_into({2: "<I", 1: "<H", 0: "<B"}[r_length], s.data, r_address, new & mask)
                    continue
                r_address = w0
                r_symbolnum = w1 & 0xFFFFFF
                r_pcrel = (w1 >> 24) & 1
                r_length = (w1 >> 25) & 3
                r_extern = (w1 >> 27) & 1
                r_type = (w1 >> 28) & 0xF
                if r_type == GENERIC_RELOC_PAIR:
                    continue
                fmt = {2: "<i", 1: "<h", 0: "<b"}[r_length]
                size = 1 << r_length
                cur = struct.unpack_from(fmt, s.data, r_address)[0]
                place_old = s.addr + r_address
                place_new = s.newaddr + r_address
                if r_extern:
                    target = sym_addr(o, r_symbolnum)
                    if r_pcrel:
                        new = target + cur + place_old - place_new
                    else:
                        new = target + cur
                else:
                    if r_symbolnum == 0:  # R_ABS
                        continue
                    ts = o.sects[r_symbolnum - 1]
                    if ts.newaddr is None:
                        raise SystemExit(f"ld386: {o.path}: relocation into dropped section {ts.segname},{ts.sectname}")
                    if r_pcrel:
                        target_old = cur + place_old + size
                        new = target_old + (ts.newaddr - ts.addr) - (place_new + size)
                    else:
                        new = cur + (ts.newaddr - ts.addr)
                mask = (1 << (8 * size)) - 1
                struct.pack_into({2: "<I", 1: "<H", 0: "<B"}[r_length], s.data, r_address, new & mask)

    if undefined:
        names = sorted({n for n, _ in undefined})
        print(f"ld386: {len(names)} undefined symbols:", file=sys.stderr)
        for n in names[:200]:
            src = next(p for nn, p in undefined if nn == n)
            print(f"  {n}  (from {src})", file=sys.stderr)
        raise SystemExit(1)

    if rt_sec:
        table = []
        missing = []
        for ppc, name in rt_own:
            if name in defined:
                table.append((ppc, addr_of_def(*defined[name])))
            elif name in absdefs:
                table.append((ppc, absdefs[name]))
            else:
                missing.append(name)
        if missing:
            raise SystemExit(f"ld386: --rt-funcs: {len(missing)} functions not defined, e.g. {missing[:5]}")
        for frag in rt_frags:
            table += struct.iter_unpack("<II", frag)
        table.sort()
        blob = rt_sec[6]
        struct.pack_into("<I", blob, 0, len(table))
        struct.pack_into(f"<{2 * len(table)}I", blob, 8, *[v for pair in table for v in pair])

    want = a.entry if a.entry in defined or a.entry in synthetic else "_" + a.entry
    if want in defined:
        entry = addr_of_def(*defined[want])
    elif want in synthetic:
        entry = synthetic[want]
    elif a.flat:
        entry = base          # a prelinked library image has no entry point
    else:
        raise SystemExit(f"ld386: entry symbol {a.entry} not found")

    def write_map():
        with open(a.o + ".map", "w") as mf:
                for name in sorted(defined, key=lambda n: addr_of_def(*defined[n])):
                        mf.write(f"{addr_of_def(*defined[name]):08x} {name}\n")
                for o in objs:   # local symbols too (static functions, .lcomm data)
                        for idx, (name, typ, sect, desc, value) in enumerate(o.syms):
                            if not (typ & N_STAB) and (typ & N_TYPE) == N_SECT and not (typ & N_EXT) and name:
                                    mf.write(f"{addr_of_def(o, idx):08x} {name} (local, {os.path.basename(o.path)})\n")

    if a.flat:
        nz = [x for x in out_sections if not x[4]]
        end = max(x[2] + x[3] for x in nz)
        img = bytearray(end - base)
        for sg, sn, start, ssize, zf, sl, blob in nz:
            for s in sl:
                img[s.newaddr - base:s.newaddr - base + len(s.data)] = s.data
            if blob is not None:
                img[start - base:start - base + len(blob)] = blob
        open(a.o, "wb").write(img)
        write_map()
        bss_end = max(x[2] + x[3] for x in out_sections)
        print(f"ld386: {a.o}: flat image {len(img)} bytes at {base:#x}, bss to {bss_end:#x}, entry {entry:#x}")
        return

    # ---- symbol table (all external definitions + section locals), placed in __LINKEDIT
    sect_index = {}
    for n, (seg, sect, start, size, zf, sl, blob) in enumerate(out_sections, 1):
        sect_index[(seg, sect)] = n

    def out_sect_of(vmaddr):
        for n, (seg, sect, start, size, zf, sl, blob) in enumerate(out_sections, 1):
            if start <= vmaddr < start + max(size, 1):
                return n
        return 0

    symtab = b""
    strtab = bytearray(b" \0")
    if a.symtab:
        entries = []
        for name in sorted(defined):
            o, idx = defined[name]
            v = addr_of_def(o, idx)
            entries.append((name, N_SECT | N_EXT, out_sect_of(v), 0, v))
        for name, v in sorted(common_addr.items()):
            entries.append((name, N_SECT | N_EXT, out_sect_of(v), 0, v))
        for name, v in synthetic.items():
            if name not in defined:
                entries.append((name, N_SECT | N_EXT if name == "__mh_execute_header" else N_ABS | N_EXT,
                                1 if name == "__mh_execute_header" else 0, 0x10 if name == "__mh_execute_header" else 0, v))
        buf = bytearray()
        for name, typ, sect, desc, v in entries:
            strx = len(strtab)
            strtab += name.encode("latin-1") + b"\0"
            buf += struct.pack("<IBBhI", strx, typ, sect, desc, v & 0xFFFFFFFF)
        symtab = bytes(buf)
        while len(strtab) % 4:
            strtab += b"\0"

    # ---- write
    secs_by_seg = {seg: [x for x in out_sections if x[0] == seg] for seg in seg_order}
    lc = bytearray()
    ncmds = 0
    if not a.no_pagezero:
        lc += struct.pack("<II16sIIIIIIII", LC_SEGMENT, 56, b"__PAGEZERO", 0, PAGE, 0, 0, 0, 0, 0, 0)
        ncmds += 1
    # file offsets: segments laid out contiguously in file in vm order (zerofill tails not stored)
    fileoff = 0
    seg_file = {}
    for seg, vm, size in seg_layout:
        secs = secs_by_seg[seg]
        nz = [x for x in secs if not x[4]]
        filesize = (max(x[2] + x[3] for x in nz) - vm) if nz else (PAGE if seg == "__TEXT" else 0)
        if seg == "__TEXT":
            filesize = max(filesize, PAGE)
        filesize = (filesize + PAGE - 1) & ~(PAGE - 1) if filesize else 0
        seg_file[seg] = (fileoff, filesize)
        fileoff += filesize
    raws = []   # prelinked libraries: stored after the program's segments, mapped at their fixed addresses
    for name, vm, vms, f in a.raw_segment:
        data = open(f, "rb").read()
        fsz = (len(data) + PAGE - 1) & ~(PAGE - 1)
        raws.append((name, int(vm, 0), max(int(vms, 0), fsz), fileoff, fsz, data))
        fileoff += fsz
    linkedit_vm = max([vm + size for _, vm, size in seg_layout] + [vm + vs for _, vm, vs, _, _, _ in raws])
    linkedit_off = fileoff
    linkedit_size = len(symtab) + len(strtab) if a.symtab else 0

    for seg, vm, size in seg_layout:
        secs = secs_by_seg[seg]
        off, fsz = seg_file[seg]
        prot = 5 if seg in ("__TEXT", "__KLD") else 3
        lc += struct.pack("<II16sIIIIIIII", LC_SEGMENT, 56 + 68 * len(secs), seg.encode(), vm, size,
                          off, fsz, 7, prot, len(secs), 0)
        for sg, sn, start, ssize, zf, sl, blob in secs:
            align = max([s.align for s in sl] or [4])
            lc += struct.pack("<16s16sIIIIIIIII", sn.encode(), sg.encode(), start, ssize,
                              0 if zf else start - vm + off, align, 0, 0, S_ZEROFILL if zf else 0, 0, 0)
        ncmds += 1
    for name, vm, vms, off, fsz, data in raws:
        lc += struct.pack("<II16sIIIIIIII", LC_SEGMENT, 56, name.encode()[:16], vm, vms, off, fsz, 7, 5, 0, 0)
        ncmds += 1
    if a.symtab:
        lsize = (linkedit_size + PAGE - 1) & ~(PAGE - 1)
        lc += struct.pack("<II16sIIIIIIII", LC_SEGMENT, 56, b"__LINKEDIT", linkedit_vm, lsize,
                          linkedit_off, linkedit_size, 7, 1, 0, 0)
        ncmds += 1
        lc += struct.pack("<6I", LC_SYMTAB, 24, linkedit_off, len(symtab) // 12, linkedit_off + len(symtab), len(strtab))
        ncmds += 1
    regs = [0] * 16
    regs[10] = entry  # eip
    lc += struct.pack("<IIII", LC_UNIXTHREAD, 16 + 64, a.thread_flavor & 0xFFFFFFFF, 16) + struct.pack("<16I", *regs)
    ncmds += 1
    hdr = struct.pack("<7I", MH_MAGIC, CPU_TYPE_I386, CPU_SUBTYPE_I386_ALL, 2, ncmds, len(lc), 0x1)
    if len(hdr) + len(lc) > PAGE * PAGES:
        raise SystemExit(f"ld386: load commands exceed the {PAGES} header page(s)")

    out = bytearray(linkedit_off + linkedit_size)
    for seg, vm, size in seg_layout:
        off, fsz = seg_file[seg]
        for sg, sn, start, ssize, zf, sl, blob in secs_by_seg[seg]:
            if zf:
                continue
            if blob is not None:
                o = start - vm + off
                out[o:o + len(blob)] = blob
            for s in sl:
                o = s.newaddr - vm + off
                out[o:o + len(s.data)] = s.data
    for name, vm, vms, off, fsz, data in raws:
        out[off:off + len(data)] = data
    out[0:len(hdr) + len(lc)] = hdr + lc
    if a.symtab:
        out[linkedit_off:linkedit_off + len(symtab)] = symtab
        out[linkedit_off + len(symtab):linkedit_off + linkedit_size] = strtab
    open(a.o, "wb").write(out)
    os.chmod(a.o, 0o755)
    write_map()
    print(f"ld386: {a.o}: entry {entry:#x}, {len(out)} bytes, segments "
          + ", ".join(f"{n}@{vm:#x}" for n, vm, _ in seg_layout))


if __name__ == "__main__":
    main()
