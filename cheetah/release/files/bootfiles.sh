#!/bin/sh
# TenLives: makes the new system start.  bootfiles.sh TARGET
#  - the system gets its own loader, kernel and Wi-Fi firmware, is marked startable ("blessed") for the Mac's firmware, and has its own icon and
#    the disk's name in the Mac's start-up menu (Option key). It starts at once; Space or Shift held down shows the choices below
#  - on the drive this installer started from, the small start volume stays the installer, but goes on to the new system the next time (once.txt)
T="$1"
X=/System/Installation/CheetahX86
say() { echo "TenLives: $*"; }
ROOT=
D=
/sbin/mount > /private/tmp/tl.m
while read dev on rest; do
  case "$rest" in "/ ("*) ROOT=$dev;; "$T ("*) D=$dev;; esac
done < /private/tmp/tl.m
case "$D" in /dev/disk*s*) ;; *) say "no disk is mounted at $T"; exit 1;; esac
say "$T is $D, the installer is $ROOT"
/bin/mkdir -p "$T/cheetah/firmware" "$T/System/Library/CoreServices"
/bin/cp $X/boot/boot.efi "$T/System/Library/CoreServices/boot.efi" && /bin/cp $X/boot/mach_kernel "$T/cheetah/mach_kernel" && /bin/cp $X/boot/version "$T/cheetah/version" && /bin/cp $X/boot/firmware/* "$T/cheetah/firmware/" || { say "the start files could not be copied"; exit 1; }
{
  echo "# TenLives start: label|kernel flags. The first one starts by itself; hold Space or Shift for this menu. self: the volume this file is on"
  echo "Start Mac OS X|rd=self himem=2"
  echo "Start Mac OS X (show messages)|rd=self -v keepconsole=1 himem=2"
  echo "Start Mac OS X (safe: basic drivers, less memory)|rd=self -v keepconsole=1 nonew=1"
  echo "Start Mac OS X (keyboard and trackpad: basic mode)|rd=self himem=2 hidboot=1"
  echo "Start Mac OS X (Wi-Fi: 2.4 GHz only)|rd=self himem=2 wifi5=0"
  echo "timeout=0"
} > "$T/cheetah/boot.txt"
/bin/cp $X/boot/cheetah.icns "$T/.VolumeIcon.icns" || say "the icon for the start-up menu could not be copied"
$X/tlbless "$T" $X/boot/label.font || { say "the disk could not be made startable"; exit 1; }
say "$T starts by itself (hold Option while the Mac starts to choose it)"
if [ "${D%s*}" = "${ROOT%s*}" ] && [ -f $X/efi-offset ]; then
  P=${D##*s}
  IP=${ROOT##*s}
  W=${ROOT%s*}
  {
    echo "# TenLives start: label|kernel flags. The first one starts by itself; hold Space or Shift for this menu. diskNsM: partition M of this drive"
    echo "Install Mac OS X|rd=disk0s$IP himem=2 ahciwrite=1"
    echo "Install Mac OS X (show messages)|rd=disk0s$IP -v keepconsole=1 himem=2 ahciwrite=1"
    echo "Install Mac OS X (safe: basic drivers, less memory)|rd=disk0s$IP -v keepconsole=1 ahciwrite=1 nonew=1"
    echo "Start Mac OS X|rd=disk0s$P himem=2"
    echo "Start Mac OS X (show messages)|rd=disk0s$P -v keepconsole=1 himem=2"
    echo "Start Mac OS X (safe: basic drivers, less memory)|rd=disk0s$P -v keepconsole=1 nonew=1"
    echo "timeout=0"
    echo "own=$P"
  } > /private/tmp/tl.boot.txt
  echo "rd=disk0s$P himem=2" > /private/tmp/tl.once.txt
  # the start volume's own device; the whole disk cannot be opened for writing while one of its partitions is mounted
  onto() { { [ -c /dev/r${W#/dev/}s1 ] && $X/fatput /dev/r${W#/dev/}s1 $1 $2; } || $X/fatput /dev/r${W#/dev/}@`/bin/cat $X/efi-offset` $1 $2; }
  onto cheetah/boot.txt /private/tmp/tl.boot.txt && onto cheetah/once.txt /private/tmp/tl.once.txt && say "this drive goes on with the new system the next time" || say "the start volume could not be changed"
fi
exit 0
