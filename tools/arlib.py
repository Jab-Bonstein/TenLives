"""Minimal BSD `ar` archive reader/writer for i386 Mach-O objects (no symbol table needed:
our linker force-loads every member)."""
import os

MAGIC = b"!<arch>\n"


def read_members(path):
    """Return [(name, bytes)] for an object file or every object member of an archive."""
    data = open(path, "rb").read()
    if not data.startswith(MAGIC):
        return [(os.path.basename(path), data)]
    out, off = [], 8
    while off + 60 <= len(data):
        hdr = data[off:off + 60]
        name = hdr[:16].decode("latin-1").strip()
        size = int(hdr[48:58].decode().strip())
        body = data[off + 60:off + 60 + size]
        if name.startswith("#1/"):  # BSD long name stored at start of body
            n = int(name[3:])
            name, body = body[:n].rstrip(b"\0").decode("latin-1"), body[n:]
        off += 60 + size + (size & 1)
        if name.startswith("__.SYMDEF"):
            continue
        out.append((name, body))
    return out


def write_archive(path, members):
    buf = bytearray(MAGIC)
    seen = {}
    for name, body in members:
        # keep names unique so members never shadow each other
        k = seen.get(name, 0)
        seen[name] = k + 1
        if k:
            name = f"{k}_{name}"
        nb = name.encode("latin-1")
        payload = nb + b"\0" * ((-len(nb)) % 4) + body
        hdr = f"#1/{len(nb) + ((-len(nb)) % 4):<13}{0:<12}{0:<6}{0:<6}{0o100644:<8o}{len(payload):<10}`\n".encode()
        assert len(hdr) == 60
        buf += hdr + payload
        if len(payload) & 1:
            buf += b"\n"
    open(path, "wb").write(buf)


def is_archive(path):
    with open(path, "rb") as f:
        return f.read(8) == MAGIC
