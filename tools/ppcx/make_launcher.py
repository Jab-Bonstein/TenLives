#!/usr/bin/env python3
"""Make ppcx-launch: a minimal PowerPC Mach-O executable that links the system frameworks PowerPC apps use.

Translated like any program (tools/build_i386.sh), it carries the native translation of those frameworks. Its own
code is never run: the runtime's Mach-O loader (runtime/rt_macho.c) maps the app named in argv[1] in its place,
binds the app against the frameworks and starts it (the app's own code runs in the interpreter / translator).

usage: make_launcher.py <sysroot> <out-file> [lib ...]   (default libs: everything a 10.0-era app may link)"""
import os, struct, sys

DEFAULT = [
    "/usr/lib/libSystem.B.dylib", "/usr/lib/libobjc.A.dylib", "/usr/lib/libz.1.1.3.dylib",
    "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation",
    "/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation",
    "/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit",
    "/System/Library/Frameworks/Cocoa.framework/Versions/A/Cocoa",
    "/System/Library/Frameworks/Carbon.framework/Versions/A/Carbon",
    "/System/Library/Frameworks/ApplicationServices.framework/Versions/A/ApplicationServices",
    "/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices",
    "/System/Library/Frameworks/IOKit.framework/Versions/A/IOKit",
    "/System/Library/Frameworks/QuickTime.framework/Versions/A/QuickTime",
    "/System/Library/Frameworks/CoreAudio.framework/Versions/A/CoreAudio",
    "/System/Library/Frameworks/AudioToolbox.framework/Versions/A/AudioToolbox",
    "/System/Library/Frameworks/AudioUnit.framework/Versions/A/AudioUnit",
    "/System/Library/Frameworks/OpenGL.framework/Versions/A/OpenGL",
    "/System/Library/Frameworks/AGL.framework/Versions/A/AGL",
    "/System/Library/Frameworks/GLUT.framework/Versions/A/GLUT",
    "/System/Library/Frameworks/vecLib.framework/Versions/A/vecLib",
    "/System/Library/Frameworks/ScreenSaver.framework/Versions/A/ScreenSaver",
    "/System/Library/Frameworks/Security.framework/Versions/A/Security",
    "/System/Library/Frameworks/Message.framework/Versions/B/Message",
    "/System/Library/Frameworks/DrawSprocket.framework/Versions/A/DrawSprocket",
    "/System/Library/Frameworks/CoreMIDI.framework/Versions/A/CoreMIDI",
    "/System/Library/PrivateFrameworks/HIServices.framework/Versions/A/HIServices",
]

TEXT_ADDR = 0x2F000000          # out of the way of apps (0x1000...) and the native runtime (0x30000000)
LC_SEGMENT, LC_SYMTAB, LC_UNIXTHREAD, LC_DYSYMTAB, LC_LOAD_DYLIB, LC_LOAD_DYLINKER = 1, 2, 5, 0xB, 0xC, 0xE


def pad(b, n=4):
    return b + b'\0' * (-len(b) % n)


def build(libs):
    code = struct.pack('>4I', 0x38600000, 0x38000001, 0x44000002, 0x4E800020)   # li r3,0; li r0,1 (exit); sc; blr
    cmds = []
    hdr_size = 28
    # sizes first (segment commands carry file offsets)
    def seg(name, vmaddr, vmsize, fileoff, filesize, prot, sects):
        body = struct.pack('>16sIIIIIIII', name.encode(), vmaddr, vmsize, fileoff, filesize, prot, prot, len(sects), 0)
        for s in sects:
            body += s
        return struct.pack('>II', LC_SEGMENT, 8 + len(body)) + body

    def sect(sname, segname, addr, size, off, flags):
        return struct.pack('>16s16sIIIIIIIII', sname.encode(), segname.encode(), addr, size, off, 2, 0, 0, flags, 0, 0)

    dylinker = pad(struct.pack('>III', LC_LOAD_DYLINKER, 0, 12) + b'/usr/lib/dyld\0')
    dylinker = struct.pack('>III', LC_LOAD_DYLINKER, len(dylinker), 12) + dylinker[12:]
    dylibs = []
    for l in libs:
        body = pad(struct.pack('>IIIIII', LC_LOAD_DYLIB, 0, 24, 2, 0x10000, 0x10000) + l.encode() + b'\0')
        dylibs.append(struct.pack('>II', LC_LOAD_DYLIB, len(body)) + body[8:])
    thread_state = [0] * 40
    thread_state[0] = TEXT_ADDR + 0x1000          # srr0
    unixthread = struct.pack('>IIII', LC_UNIXTHREAD, 16 + 160, 1, 40) + struct.pack('>40I', *thread_state)
    # layout: header + cmds in the first page of __TEXT, code at +0x1000; __LINKEDIT after
    text_size = 0x2000
    linkedit_off = text_size
    strtab = b'\0\0\0\0'
    symtab = struct.pack('>IIIIII', LC_SYMTAB, 24, 0, 0, linkedit_off, len(strtab))
    dysymtab = struct.pack('>II', LC_DYSYMTAB, 80) + b'\0' * 72
    pagezero = seg('__PAGEZERO', 0, 0x1000, 0, 0, 0, [])     # only for the shape; the app's own replaces it
    text = seg('__TEXT', TEXT_ADDR, text_size, 0, text_size, 5,
               [sect('__text', '__TEXT', TEXT_ADDR + 0x1000, len(code), 0x1000, 0x80000400)])
    data = seg('__DATA', TEXT_ADDR + text_size, 0x1000, 0, 0, 3, [])
    linkedit = seg('__LINKEDIT', TEXT_ADDR + text_size + 0x1000, 0x1000, linkedit_off, len(strtab), 1, [])
    cmds = [text, data, linkedit, dylinker] + dylibs + [symtab, dysymtab, unixthread]
    sizeofcmds = sum(len(c) for c in cmds)
    assert hdr_size + sizeofcmds < 0x1000, sizeofcmds
    header = struct.pack('>7I', 0xFEEDFACE, 18, 0, 2, len(cmds), sizeofcmds, 0x1 | 0x4)
    out = bytearray(header + b''.join(cmds))
    out += b'\0' * (0x1000 - len(out))
    out += code + b'\0' * (0x1000 - len(code))
    out += strtab
    return bytes(out)


def main():
    sysroot, out = sys.argv[1], sys.argv[2]
    libs = sys.argv[3:] or DEFAULT
    present = [l for l in libs if os.path.exists(sysroot + l)]
    for l in libs:
        if l not in present:
            print('not in sysroot, skipped:', l)
    data = build(present)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    open(out, 'wb').write(data)
    os.chmod(out, 0o755)
    print(f'{out}: {len(data)} bytes, {len(present)} libraries')


if __name__ == '__main__':
    main()
