#!/bin/sh
# TenLives, test builds only: a Mac without Ethernet gets a new kernel without a new installation, and gives its logs back.
#   disk-update.sh [FOLDER WITH THE VOLUMES] [FOLDER OF THE START FILES] [FOLDER FOR THE LOGS] [seconds to look]
# Every other disk with an installed TenLives (it has its own start files in /cheetah): kernel replaced when its version is another
# one, the old one kept as mach_kernel.old. Never while Disk Utility runs, which may be erasing the disk.
V=${1:-/Volumes}
X=${2:-/System/Installation/CheetahX86}
L=${3:-/private/var/tmp/from-disk}
N=${4:-60}
NEW=
[ -f "$X/boot/version" ] && read NEW < "$X/boot/version"
[ -n "$NEW" ] || exit 0
done=
t=0
while [ $t -lt $N ]; do
  for v in "$V"/*; do
    [ -f "$v/cheetah/mach_kernel" -a -d "$v/Library/TenLives" -a ! -h "$v" ] || continue
    case "$done" in *"|$v|"*) continue;; esac
    case "`/bin/ps -axww`" in *"Disk Utility.app"*) exit 0;; esac
    done="$done|$v|"
    /bin/mkdir -p "$L"
    for f in private/var/log/system.log private/var/tmp/kernel.log private/var/tmp/cheetah-rt.log private/var/tmp/net-status.txt private/var/log/nettime.log Library/TenLives/install.log; do
      [ -f "$v/$f" ] && /bin/dd if="$v/$f" of="$L/${f##*/}" bs=1048576 count=16 2>/dev/null
    done
    OLD=none
    [ -f "$v/cheetah/version" ] && read OLD < "$v/cheetah/version"
    if [ "$OLD" = "$NEW" ]; then echo "$v: kernel $OLD is current"; continue; fi
    if /bin/cp "$X/boot/mach_kernel" "$v/cheetah/mach_kernel.new"; then
      /bin/mv -f "$v/cheetah/mach_kernel" "$v/cheetah/mach_kernel.old"
      /bin/mv -f "$v/cheetah/mach_kernel.new" "$v/cheetah/mach_kernel" && echo "$NEW" > "$v/cheetah/version"
      /bin/sync
      echo "$v: kernel $OLD -> $NEW"
    else
      /bin/rm -f "$v/cheetah/mach_kernel.new"
      echo "$v: the new kernel could not be copied; nothing changed"
    fi
  done
  /bin/sleep 2
  t=$(($t + 2))
done
