<p align="center"><img src="docs/images/tenlives.png" alt="Mac OS X Cheetah on an iMac, a MacBook Pro and a MacBook Air" width="900"></p>

# TenLives

**Run Mac OS X 10.0 "Cheetah" natively on an Intel Mac.**

Mac OS X 10.0 came out in 2001 and only ever ran on PowerPC Macs. TenLives takes your own install disc, translates everything on it to Intel, and writes a startup
drive. There is no emulator: the Mac starts Cheetah by itself, and you install it with Apple's own installer.

> **You need your own Mac OS X 10.0.3 install disc** (or an image of it). TenLives contains no part of Mac OS X. Everything of Apple's is read from your disc, on your Mac.

## What you need

- **To make the drive:** a Mac with macOS 11 Big Sur or later, Apple silicon or Intel, and an internet connection
- **Your disc:** Mac OS X 10.0.3, as an `.iso` or `.dmg`
- **A USB drive:** 4 GB for the installer alone, or 32 GB or more to also install Mac OS X on it. **The whole drive is erased.**
- **To run it:** an Intel Mac without a T2 chip (see below)

## How to use it

1. Open TenLives and choose the image of your disc.
2. Add PowerPC apps of your own, if you like. They are translated too.
3. Choose a USB drive and press **Create**. TenLives builds the installer and writes the drive.
4. Plug the drive into the Intel Mac, hold **Option** while it starts, and choose **Install Mac OS X**.
5. Install it with Apple's Installer, on the same drive or on a disk inside the Mac. Disk Utility is in the Installer menu, if the disk has to be erased first.

TenLives isn't signed with a paid Apple developer account, so macOS asks before opening it the first time: open **System Settings > Privacy & Security** and click
**Open Anyway**.

> **Installing on a disk inside the Mac erases that disk.** Back up first. This is an experiment on old hardware, not something for the Mac you depend on.

## Tested Macs

| Mac | Result |
|---|---|
| MacBook Pro, 2011 | ✅ Works |
| MacBook Air, 2015 | ✅ Works |

Other Intel Macs may work and haven't been tested. Macs with a T2 chip (2018 to 2020, and the iMac Pro) don't work. If you try another one, please
[tell us how it went](../../issues/new/choose).

## What works

| | |
|---|---|
| ✅ | Starting from USB and from internal disks |
| ✅ | Built-in screen, keyboard and trackpad, with two-finger scrolling |
| ✅ | Sound from the built-in speakers |
| ✅ | Wi-Fi, with the original AirPort menu |
| ✅ | Ethernet |
| ✅ | Battery level, brightness and volume keys |
| ✅ | The apps on the disc, such as Finder, TextEdit, QuickTime Player, Sherlock and System Preferences |
| ✅ | Today's websites in Internet Explorer 5, through a helper called WebBridge |
| 🟡 | Your own PowerPC apps: many open, some don't |
| 🟡 | Sleep: the screen goes dark, but the Mac doesn't sleep deeply |
| ❌ | Graphics acceleration, Bluetooth, more than one processor core |

iTunes isn't included, because it isn't on the 10.0.3 disc.

## Something doesn't work?

In the app, choose **Help > Report an Issue**, or [open an issue here](../../issues/new/choose).

## More

- [How it works](docs/how-it-works.md)
- [Building it from source](docs/building.md)
- [Licences](NOTICE.md): our own code is MIT. The kernel changes are under Apple's open-source licence, and the Linux Wi-Fi drivers under the GPL.

Made by [Jab-Bonstein](https://github.com/Jab-Bonstein) with [Claude](https://claude.com/claude-code).

Mac, Mac OS X, MacBook and iMac are trademarks of Apple Inc. TenLives is not connected with Apple.
