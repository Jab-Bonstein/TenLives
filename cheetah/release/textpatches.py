"""TenLives' changes to Mac OS X's own start-up scripts, made on the user's Mac from the files of the user's disc (nothing of Apple's is
kept here but the lines that are replaced).  patched(path, original bytes) -> new bytes."""
RC_SWAP = """# Cheetah: dynamic_pager can't grow swap yet (its low-swap trigger never arrives). tenlives-swap uses the 80 MB files
# that are there from the last start and makes one when there is none (four with little memory); tenlives-keep adds more when needed.
/usr/libexec/tenlives-swap start || dynamic_pager -H 40000000 -L 2000000000 -S 80000000 -F ${swapdir}/swapfile
"""
NIDB = """# Cheetah: a database left half-written by a power cut is replaced (without this the start waited for it for ever)
[ -x /usr/libexec/tenlives-nidb ] && /usr/libexec/tenlives-nidb start
if [ ! -d /var/db/netinfo/local.nidb ]; then
"""
NIBINDD = """# Cheetah: debug mode (-d) stays in the foreground -- the normal fork + "signal the parent"
# start-up shut NetInfo down right away on Cheetah x86. Run it in the background and give
# netinfod a moment to register before lookupd and the first-boot account need it.
nibindd -d > /dev/null 2>&1 &
sleep 5
"""
LOOKUPD = """# Cheetah: lookupd forks; its parent waits for the child's SIGTERM. That parent was sometimes left STOPPED and
# the script (and SystemStarter, and the boot) waited on it forever. Detach it from the console, wait at most
# 10 s, and wake it if it got stopped so it can take its pending SIGTERM.
lookupd < /dev/null > /dev/null 2>&1 &
LPID=$!
i=0
while kill -0 $LPID 2> /dev/null && [ $i -lt 10 ]; do sleep 1; i=$((i+1)); done
kill -CONT $LPID 2> /dev/null
"""
EDITS = {
    "/private/etc/rc": [
        ("    kextd", "    kextd &   # Cheetah\n"),
        ("    /System/Library/CoreServices/WindowServer", "    : # Cheetah: loginwindow starts the WindowServer, so the Happy Mac stays up until login\n"),
        ("    rm -rf ${swapdir}/swap*", "    : # Cheetah: the swap files stay and are used again (tenlives-swap): new ones take a hard disk minutes\n"),
        ("dynamic_pager -H 40000000 -L 160000000 -S 80000000 -F ${swapdir}/swapfile", RC_SWAP),
        ("SystemStarter ${VerboseFlag}", "# Cheetah: text-mode SystemStarter (the QuartzDisplay plugin crashes)\nSystemStarter -v\n")],
    "/System/Library/StartupItems/DirectoryServices/DirectoryServices": [("if [ ! -d /var/db/netinfo/local.nidb ]; then", NIDB), ("nibindd", NIBINDD), ("lookupd", LOOKUPD)],
    "/System/Library/StartupItems/Network/Network": [
        ("ipconfig waitall > /dev/null 2>&1", '# Cheetah: no network driver yet -- "ipconfig waitall" waited 61 s for nothing\n# ipconfig waitall > /dev/null 2>&1\n')],
    "/usr/libexec/create_nidb": [
        ("use Sys::Hostname;", "# Cheetah: Sys::Hostname is an XS bundle (not translated)\nsub hostname { my $h = `/bin/hostname`; chomp $h; return $h; }\n"),
        ("	else { $master = hostname; }", "	else { $master = hostname(); }\n")],
    "/System/Library/SystemConfiguration/Kicker.bundle/Resources/restart-lookupd": [
        ("kill -HUP*", "[ -x /usr/libexec/tenlives-dnsfirst ] && /usr/libexec/tenlives-dnsfirst\n+")],
}


def patched(path, data):
    L = data.decode("latin1").split("\n")
    for old, new in EDITS[path]:
        pre = old.endswith("*"); i = next((i for i, l in enumerate(L) if (l.startswith(old[:-1]) if pre else l == old)), None)
        if i is None: raise SystemExit(f"{path}: the line {old!r} is not in this disc's file")
        keep = [L[i]] if new.endswith("+") else []; L[i:i + 1] = new.rstrip("+").rstrip("\n").split("\n") + keep
    return "\n".join(L).encode("latin1")


def edited(path, data):
    """Files that are not text (file_edits.json): a few bytes changed in the user's own copy, so neither the old nor the new file is ever shipped."""
    import hashlib, json, os
    e = next(x for x in json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "file_edits.json"))) if x["path"] == path)
    if hashlib.sha1(data).hexdigest() != e["sha1"]: raise SystemExit(f"{path}: not the file of Mac OS X 10.0.3")
    out, at = b"", 0
    for o, old, new in e["edits"]:
        old = bytes.fromhex(old); assert data[o:o + len(old)] == old; out += data[at:o] + bytes.fromhex(new); at = o + len(old)
    out += data[at:]
    if hashlib.sha1(out).hexdigest() != e["result"]: raise SystemExit(f"{path}: the change did not work")
    return out
