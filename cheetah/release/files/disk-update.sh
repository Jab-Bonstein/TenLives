#!/bin/sh
# TenLives, test builds only: a Mac without Ethernet gets a new kernel without a new installation, and gives its logs back.
# New files are written beside the old ones and renamed: Cheetah cannot refill a file made by today's macOS ("no such file or directory").
#   disk-update.sh [FOLDER WITH THE VOLUMES] [FOLDER OF THE START FILES] [FOLDER FOR THE LOGS] [seconds to look]
# Every other disk with an installed TenLives (it has its own start files in /cheetah): kernel replaced when its version is another
# one, the old one kept as mach_kernel.old. Never while Disk Utility runs, which may be erasing the disk.
# And the file with the translated apps of the Internet Explorer kind (iTunes, iMovie), when the drive has a newer one for exactly
# this installation: it only fits the shared libraries it was made with, so their checksum must be the expected one.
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
    for f in private/var/log/system.log private/var/tmp/kernel.log private/var/tmp/cheetah-rt.log private/var/tmp/net-status.txt private/var/tmp/cfmlaunch.log private/var/log/nettime.log private/var/log/tenlives-menus.log Library/TenLives/install.log; do
      [ -f "$v/$f" ] && /bin/dd if="$v/$f" of="$L/${f##*/}" bs=1048576 count=16 2>/dev/null
    done
    A="$v/System/Library/Frameworks/Carbon.framework/Versions/A/Support"
    # what the apps of the Internet Explorer kind need: is it all there, and undamaged?
    {
      /bin/date
      /bin/ls -la "$A" "$v/Library/TenLives" "$v/private/var/vm" "$v/private/var/tmp" "$v/private/var/tmp/ppcx"
      "$v/usr/bin/cksum" "$A/LaunchCFMApp" "$A/LaunchCFMApp.ie" "$v/System/Library/CheetahX86/libs.img"
      /bin/df -k
    } > "$L/apps-check.txt" 2>&1
    # what the check of this disk said when it was mounted; which files share a place with another one
    /usr/bin/sed -n -e '/Reserved fields/d' -e '/^\*\*\*/d' -e '/^\*\*/p' -e '/^   /p' -e '/FILESYSTEM/p' /private/var/tmp/autodiskmount.log > "$L/disk-check.txt" 2>/dev/null
    for i in `/usr/bin/sed -n 's/.*Overlapped extent allocation (file \([0-9]*\)d*).*/\1/p' "$L/disk-check.txt" 2>/dev/null`; do
      echo "file $i:"; "$v/usr/bin/find" "$v/" -xdev -inum $i -print
    done >> "$L/disk-check.txt" 2>&1
    if [ -f "$X/update/LaunchCFMApp.ie" ]; then
      read WANT < "$X/update/libs"
      read ID < "$X/update/version"
      HAS=none
      [ -f "$v/Library/TenLives/apps-version" ] && read HAS < "$v/Library/TenLives/apps-version"
      set -- `"$v/usr/bin/cksum" "$v/System/Library/CheetahX86/libs.img" 2>/dev/null`
      LIBS="$1 $2"
      # the version file alone proves nothing: the file itself must be the right one
      if [ "$HAS" = "$ID" ]; then
        set -- `"$v/usr/bin/cksum" "$A/LaunchCFMApp.ie" 2>/dev/null`
        read WANT2 < "$X/update/sum"
        [ "$1 $2" = "$WANT2" ] || { echo "$v: the apps file is damaged or missing ($1 $2)"; HAS=damaged; }
        set -- $LIBS
      fi
      if [ "$HAS" = "$ID" ]; then echo "$v: apps $ID are current"
      elif [ "$1 $2" != "$WANT" ]; then echo "$v: other shared libraries ($1 $2): its apps stay as they are"
      elif /bin/cp "$X/update/LaunchCFMApp.ie" "$A/LaunchCFMApp.new"; then
        set -- `"$v/usr/bin/cksum" "$A/LaunchCFMApp.new" 2>/dev/null`
        read WANT < "$X/update/sum"
        if [ "$1 $2" = "$WANT" ]; then
          "$v/usr/sbin/chown" root:wheel "$A/LaunchCFMApp.new"
          /bin/chmod 755 "$A/LaunchCFMApp.new"
          [ "$HAS" = damaged -o -f "$A/LaunchCFMApp.old" -o ! -f "$A/LaunchCFMApp.ie" ] || /bin/mv "$A/LaunchCFMApp.ie" "$A/LaunchCFMApp.old"
          /bin/mv -f "$A/LaunchCFMApp.new" "$A/LaunchCFMApp.ie" && echo "$ID" > "$v/Library/TenLives/apps-version.new" && /bin/mv -f "$v/Library/TenLives/apps-version.new" "$v/Library/TenLives/apps-version"
          /bin/sync
          echo "$v: apps $HAS -> $ID"
        else
          /bin/rm -f "$A/LaunchCFMApp.new"
          echo "$v: the new apps file arrived damaged ($1 $2); nothing changed"
        fi
      else
        /bin/rm -f "$A/LaunchCFMApp.new"
        echo "$v: the new apps file could not be copied; nothing changed"
      fi
    fi
    # the login program (Dec 27: it starts the menu bar's clock); made for exactly these shared libraries too
    G="$v/System/Library/CoreServices/loginwindow.app"
    if [ -f "$X/update/loginwindow" -a -f "$G/loginwindow" ]; then
      read WANT < "$X/update/libs"
      set -- `"$v/usr/bin/cksum" "$v/System/Library/CheetahX86/libs.img" 2>/dev/null`
      LIBS="$1 $2"
      set -- `"$v/usr/bin/cksum" "$G/loginwindow" 2>/dev/null`
      HAS="$1 $2"
      read SUM < "$X/update/login-sum"
      if [ "$HAS" != "$SUM" -a "$LIBS" = "$WANT" ] && /bin/cp "$X/update/loginwindow" "$G/loginwindow.new"; then
        set -- `"$v/usr/bin/cksum" "$G/loginwindow.new" 2>/dev/null`
        if [ "$1 $2" = "$SUM" ]; then
          "$v/usr/sbin/chown" root:wheel "$G/loginwindow.new"
          /bin/chmod 755 "$G/loginwindow.new"
          /bin/mv -f "$G/loginwindow.new" "$G/loginwindow"
          /bin/sync
          echo "$v: new login program"
        else
          echo "$v: the new login program arrived damaged ($1 $2); nothing changed"
        fi
      fi
      /bin/rm -f "$G/loginwindow.new"
    fi
    # the small program that starts them
    if [ -f "$X/update/LaunchCFMApp" ]; then
      read WANT < "$X/update/starter-sum"
      set -- `"$v/usr/bin/cksum" "$A/LaunchCFMApp" 2>/dev/null`
      if [ "$1 $2" != "$WANT" ] && /bin/cp "$X/update/LaunchCFMApp" "$A/LaunchCFMApp.new"; then
        set -- `"$v/usr/bin/cksum" "$A/LaunchCFMApp.new" 2>/dev/null`
        if [ "$1 $2" = "$WANT" ]; then
          "$v/usr/sbin/chown" root:wheel "$A/LaunchCFMApp.new"
          /bin/chmod 755 "$A/LaunchCFMApp.new"
          /bin/mv -f "$A/LaunchCFMApp.new" "$A/LaunchCFMApp" && echo "$v: new app starter"
        else /bin/rm -f "$A/LaunchCFMApp.new"; echo "$v: the new app starter arrived damaged ($1 $2); nothing changed"
        fi
      fi
    fi
    # the Wi-Fi and battery menus with their "Join Network" window: needs no shared libraries
    H="$v/usr/libexec/tenlives-menus"
    if [ -f "$X/update/tenlives-menus" -a -f "$H" ]; then
      read WANT < "$X/update/menus-sum"
      set -- `"$v/usr/bin/cksum" "$H" 2>/dev/null`
      if [ "$1 $2" != "$WANT" ] && /bin/cp "$X/update/tenlives-menus" "$H.new"; then
        set -- `"$v/usr/bin/cksum" "$H.new" 2>/dev/null`
        if [ "$1 $2" = "$WANT" ]; then
          "$v/usr/sbin/chown" root:wheel "$H.new"
          /bin/chmod 755 "$H.new"
          /bin/mv -f "$H.new" "$H" && echo "$v: new menus"
        else echo "$v: the new menus arrived damaged ($1 $2); nothing changed"
        fi
        /bin/rm -f "$H.new"
      fi
    fi
    # files for the desktop of everybody with a home folder (only my own drive has any); a file that is there already stays
    for f in "$X/update/desktop"/*; do
      [ -f "$f" ] || continue
      for u in "$v/Users"/*; do
        [ -d "$u/Library" -a ! -f "$u/Desktop/${f##*/}" ] || continue
        set -- `/bin/ls -ldn "$u"`
        [ -d "$u/Desktop" ] || { /bin/mkdir "$u/Desktop" && "$v/usr/sbin/chown" "$3:$4" "$u/Desktop"; }
        /bin/cp "$f" "$u/Desktop/${f##*/}" && { "$v/usr/sbin/chown" "$3:$4" "$u/Desktop/${f##*/}"; /bin/chmod 644 "$u/Desktop/${f##*/}"; echo "$v: ${f##*/} is on a desktop"; }
      done
    done
    [ -f "$v/Library/TenLives/ie-crashes" ] && { /bin/rm -f "$v/Library/TenLives/ie-crashes"; echo "$v: Internet Explorer's crash counter reset"; }
    # a way out if 5 GHz makes trouble: one more line in the start menu (Space or Shift while it starts)
    if [ -f "$v/cheetah/boot.txt" ]; then
      case "`/bin/cat "$v/cheetah/boot.txt"`" in *wifi5=0*) ;; *)
        { /bin/cat "$v/cheetah/boot.txt"; echo "Start Mac OS X (Wi-Fi: 2.4 GHz only)|rd=self himem=2 wifi5=0"; } > "$v/cheetah/boot.new" && /bin/mv -f "$v/cheetah/boot.new" "$v/cheetah/boot.txt" && echo "$v: start menu has a line without 5 GHz";;
      esac
    fi
    OLD=none
    [ -f "$v/cheetah/version" ] && read OLD < "$v/cheetah/version"
    if [ "$OLD" = "$NEW" ]; then echo "$v: kernel $OLD is current"
    elif /bin/cp "$X/boot/mach_kernel" "$v/cheetah/mach_kernel.new"; then
      /bin/mv -f "$v/cheetah/mach_kernel" "$v/cheetah/mach_kernel.old"
      /bin/mv -f "$v/cheetah/mach_kernel.new" "$v/cheetah/mach_kernel" && echo "$NEW" > "$v/cheetah/version.new" && /bin/mv -f "$v/cheetah/version.new" "$v/cheetah/version"
      /bin/sync
      echo "$v: kernel $OLD -> $NEW"
    else
      /bin/rm -f "$v/cheetah/mach_kernel.new"
      echo "$v: the new kernel could not be copied; nothing changed"
    fi
    # every file of the system against the installer's own list: only read, takes a minute or less
    [ -x "$X/update/tlinstall" ] && "$X/update/tlinstall" "$v" "$X/system.tlz" --check > "$L/files-check.txt" 2>&1
    echo "$v: ready"
  done
  /bin/sleep 2
  t=$(($t + 2))
done
