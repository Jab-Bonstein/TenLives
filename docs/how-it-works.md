# How it works

Mac OS X 10.0 only ever came out for PowerPC Macs. TenLives turns the copy on your disc into one that runs on an Intel processor. There is no emulator underneath:
the finished system starts by itself, and its programs are Intel programs.

## The kernel

Apple published the source of the kernel of Mac OS X 10.0, and it still had the beginnings of an Intel version in it. We build that with today's compiler and add what
an Intel Mac needs: starting from EFI, USB, SATA and NVMe disks, sound, Wi-Fi, Ethernet, the keyboard, the trackpad, the battery and the screen's brightness.

## Everything else

The Finder, the Dock and all other programs exist only as PowerPC code. The translator reads each program and library on the disc, finds its functions, and writes
the same thing again as Intel code. That happens once, on your Mac, while the app builds the installer.

PowerPC and Intel Macs store numbers in opposite byte orders. The translated programs keep PowerPC's order in memory, so all their data, files and messages to each
other stay as they were. Each translated program carries a small runtime that converts where it talks to the kernel.

## Your own apps

PowerPC apps that you add in TenLives are translated during the build. Apps you copy over later are run by an interpreter at first, and translated for the next start.

## The web

Internet Explorer 5 can't open today's sites: it knows neither today's encryption nor today's pages. WebBridge is a small service on the same Mac that fetches the page, runs
its scripts, lays it out, and gives Internet Explorer something it can show.

## The drive

The app writes a normal startup drive: our boot loader on a small EFI volume, the installer on the second one, and, if you choose it, an empty volume to install
Mac OS X on. From there it is Apple's own installer.
