#!/usr/bin/env python3
"""Add a certificate authority to Internet Explorer 5 (Mac)'s built-in trusted list, so IE trusts the TenLives
WebBridge authority with no setup (WebBridge answers IE's https:// with certificates signed by it).

The list is the 'Prca' 134 resource "Certificate Authorities" in MS Internet Library.rsrc (IE also accepts the same
blob as the Internet Config preference of that name, which it writes only if the user edits the list). Format,
worked out Dec 21 2026 from IE's own data and code (MS Internet Library: CA_Sign / CA_ValidateSignature /
CA_SignatureBaseFunction):
  entries, each: u32 trust (1), u32 notAfter (seconds since 1904), char name[256] (C string),
                 u32 hash length (20 SHA-1 or 16 MD5, by the certificate's signature algorithm), hash[32] = that hash
                 of the TBSCertificate, u32 DER length, DER
  then a 16-byte signature: RC4(key = MD5(16 constant bytes from the library's data), MD5(entries)); with a
  "CA password" set, more key material is mixed in -- the built-in list has none.
Checks the existing signature first (so a changed IE build is refused), appends, re-signs, rebuilds the resource
file, re-reads it and checks everything again. Keeps every other resource byte for byte.

usage: ie_add_ca.py "MS Internet Library.rsrc" ca.der out.rsrc"""
import hashlib, struct, sys, datetime

KEY_CONST = bytes.fromhex("ed24c13176ad7a12b0723d7dac851c1f")	# MS Internet Library data, fragment @0xbd910 +0xf74


def rc4(k, data):
    S = list(range(256)); j = 0
    for i in range(256):
        j = (j + S[i] + k[i % len(k)]) & 255; S[i], S[j] = S[j], S[i]
    i = j = 0; o = bytearray()
    for b in data:
        i = (i + 1) & 255; j = (j + S[i]) & 255; S[i], S[j] = S[j], S[i]; o.append(b ^ S[(S[i] + S[j]) & 255])
    return bytes(o)


def sign(body):
    return rc4(hashlib.md5(KEY_CONST).digest(), hashlib.md5(body).digest())


# ---- resource fork (as a data file) read / write
def read_fork(f):
    doff, moff, dlen, mlen = struct.unpack(">IIII", f[:16])
    m = f[moff:moff + mlen]
    attrs = struct.unpack(">H", m[22:24])[0]
    tl, nl = struct.unpack(">HH", m[24:28])
    n = struct.unpack(">H", m[tl:tl + 2])[0] + 1
    out = []
    for i in range(n):
        e = m[tl + 2 + 8 * i:tl + 10 + 8 * i]
        t = e[:4]; c = struct.unpack(">H", e[4:6])[0] + 1; ro = struct.unpack(">H", e[6:8])[0]
        for j in range(c):
            r = m[tl + ro + 12 * j:tl + ro + 12 * j + 12]
            rid, no = struct.unpack(">hH", r[:4]); ra = r[4]; da = int.from_bytes(r[5:8], "big")
            ln = struct.unpack(">I", f[doff + da:doff + da + 4])[0]
            data = f[doff + da + 4:doff + da + 4 + ln]
            name = None if no == 0xFFFF else m[nl + no + 1:nl + no + 1 + m[nl + no]]
            out.append([t, rid, name, ra, data, r[8:12]])		# + the saved handle field (kept as is)
    return f[:256] + m[16:22], attrs, out


def write_fork(head, attrs, res):
    types = []
    for r in res:
        if r[0] not in types: types.append(r[0])
    data = bytearray(); names = bytearray(); refs = {t: [] for t in types}
    for t, rid, name, ra, d, hnd in res:
        da = len(data); data += struct.pack(">I", len(d)) + d
        no = 0xFFFF
        if name is not None: no = len(names); names += bytes([len(name)]) + name
        refs[t].append(struct.pack(">hHB", rid, no, ra) + da.to_bytes(3, "big") + hnd)
    tl = bytearray(struct.pack(">H", len(types) - 1)); reflists = bytearray()
    roff = 2 + 8 * len(types)
    for t in types:
        tl += t + struct.pack(">HH", len(refs[t]) - 1, roff + len(reflists))
        for x in refs[t]: reflists += x
    typelist = tl + reflists
    doff = 256; moff = doff + len(data)
    mhead = 28
    m = bytearray(struct.pack(">IIII", doff, moff, len(data), 0)) + head[256:262] + struct.pack(">H", attrs) + \
        struct.pack(">HH", mhead, mhead + len(typelist)) + typelist + names
    struct.pack_into(">I", m, 12, len(m))
    hdr = bytearray(head[:256]); struct.pack_into(">IIII", hdr, 0, doff, moff, len(data), len(m))
    return bytes(hdr) + bytes(data) + bytes(m)


# ---- the list
def entries(blob):
    body = blob[:-16]; o = 0; out = []
    while o < len(body):
        dl = struct.unpack(">I", body[o + 300:o + 304])[0]
        out.append(body[o:o + 304 + dl]); o += 304 + dl
    if o != len(body): raise SystemExit("unexpected list layout")
    return out


def der_children(b, o):
    def tlv(o):
        l = b[o + 1]; h = 2
        if l & 0x80: n = l & 0x7F; l = int.from_bytes(b[o + 2:o + 2 + n], "big"); h = 2 + n
        return o, h, l
    s, h, l = tlv(o); p = s + h; out = []
    while p < s + h + l:
        c = tlv(p); out.append(c); p = c[0] + c[1] + c[2]
    return out


def make_entry(der):
    cert = der_children(der, 0)
    tbs = der[cert[0][0]:cert[0][0] + cert[0][1] + cert[0][2]]
    f = der_children(der, cert[0][0]); i = 1 if der[f[0][0]] == 0xA0 else 0
    sigalg = der[f[i + 1][0]:f[i + 1][0] + f[i + 1][1] + f[i + 1][2]]
    md5sig = bytes.fromhex("2a864886f70d010104") in sigalg
    h = hashlib.md5(tbs).digest() if md5sig else hashlib.sha1(tbs).digest()
    val = der_children(der, f[i + 3][0])			# validity: notBefore, notAfter (UTCTime)
    na = der[val[1][0] + val[1][1]:val[1][0] + val[1][1] + val[1][2]].decode()
    yy = int(na[:2]); yy += 2000 if yy < 50 else 1900
    t = datetime.datetime(yy, int(na[2:4]), int(na[4:6]), int(na[6:8]), int(na[8:10]), int(na[10:12]))
    mac = int((t - datetime.datetime(1904, 1, 1)).total_seconds()) & 0xFFFFFFFF
    # name: the subject's values, space separated (as IE lists them)
    subj = der[f[i + 4][0]:f[i + 4][0] + f[i + 4][1] + f[i + 4][2]]
    vals = []
    for rdn in der_children(subj, 0):
        for atv in der_children(subj, rdn[0]):
            parts = der_children(subj, atv[0]); v = parts[1]
            vals.append(subj[v[0] + v[1]:v[0] + v[1] + v[2]].decode("latin-1"))
    name = " ".join(reversed(vals)).encode("mac_roman", "replace")[:255]
    return struct.pack(">II", 1, mac) + name.ljust(256, b"\0") + struct.pack(">I", len(h)) + h.ljust(32, b"\0") + \
        struct.pack(">I", len(der)) + der


def main(src, ca, dst):
    head, attrs, res = read_fork(open(src, "rb").read())
    pr = [r for r in res if r[0] == b"Prca" and r[1] == 134]
    if len(pr) != 1: raise SystemExit("no Prca 134 (Certificate Authorities) in " + src)
    blob = pr[0][4]
    if sign(blob[:-16]) != blob[-16:]: raise SystemExit("the built-in list's signature does not check out: different IE build?")
    ents = entries(blob)
    der = open(ca, "rb").read()
    new = make_entry(der)
    keep = [e for e in ents if e[304:] != der and b"TenLives WebBridge" not in e[8:264]]	# replace an older TenLives CA
    body = b"".join(keep) + new
    pr[0][4] = body + sign(body)
    out = write_fork(head, attrs, res)
    # check what we wrote
    h2, a2, r2 = read_fork(out)
    if len(r2) != len(res) or any(a != b for a, b in zip(res, r2)):
        raise SystemExit("rebuilt resource file does not match")
    b2 = [r for r in r2 if r[0] == b"Prca" and r[1] == 134][0][4]
    if sign(b2[:-16]) != b2[-16:] or entries(b2)[-1][304:] != der: raise SystemExit("re-signed list does not check out")
    open(dst, "wb").write(out)
    print(f"{len(keep) + 1} authorities ({len(ents)} built in{', old TenLives one replaced' if len(keep) < len(ents) else ''}), "
          f"signed; {len(r2)} resources written to {dst}")


if __name__ == "__main__":
    if len(sys.argv) != 4: raise SystemExit(__doc__)
    main(*sys.argv[1:])
