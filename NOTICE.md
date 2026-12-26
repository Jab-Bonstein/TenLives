# Licences

TenLives' own code (the app, the translator, the runtime, WebBridge, the menus, the installer tools, the loader) is under the MIT licence:
[`LICENSE`](LICENSE). The parts below belong to others and keep their own licences. A released app carries every full licence text in `LICENSES.txt`
(made by `cheetah/release/licenses.py`).

## In this repository

| What | Where | Licence |
|---|---|---|
| Changes to Apple's open-source kernel (xnu-124.7) and IOAudioFamily | `patches/xnu-124.7/1-darwin.patch` | Apple Public Source License 1.1 |
| Kernel build helpers from Apple's bootstrap_cmds (config, migcom, decomment, relpath, vers_string) | `hosttools/src`, `hosttools/bin/vers_string` | Apple Public Source License |
| Atheros, Broadcom full-MAC Wi-Fi and Broadcom Ethernet drivers, 802.11 stack, from OpenBSD | `patches/xnu-124.7/2-wifi-openbsd.patch` | ISC and BSD, notices in each file |
| Broadcom Wi-Fi drivers from Linux (b43, bcma, ssb) and b43-next, with our glue | `patches/xnu-124.7/3-wifi-linux-b43.patch` | GNU General Public License 2 |
| b43-fwcutter | `third_party/b43-fwcutter` | BSD |
| nanosvg | `third_party/dl-nanosvg` | zlib |
| stb_image, stb_image_write | `third_party/dl-stb` | MIT or public domain |
| Mozilla's list of certificate authorities | `third_party/cacert` | Mozilla Public License 2.0 |
| Tables of Brotli | `webbridge/text/brotli_tab.h` | MIT |

The Linux drivers and Apple's kernel have licences that don't allow one finished program made of both to be passed on. They are kept apart, compiled apart,
and joined only on the user's own Mac.

## Downloaded by `tools/fetch_sources.sh`

BearSSL 0.6 (MIT), libwebp 1.4.0 (BSD), QuickJS-ng 0.18.0 (MIT), ffmpeg 9.0.2 (LGPL 2.1, built without its GPL parts), unar 1.10.8 (LGPL 2.1),
and Apple's xnu-124.7 and cctools-573.1 (APSL). ffmpeg and unar are separate programs that TenLives starts; you can put your own in their place.

## Apple and Microsoft

This repository holds no part of Mac OS X or Internet Explorer, translated or not. All of that is read from the user's own disc, on the user's own Mac. What it
does hold are instructions for changing single functions (`*.cpatch`) and lists of addresses (`*.roots`), written by us.

The app's icon, the picture of the disc, the round picture for the Mac's start-up menu and the Macs in the README's picture show Apple's artwork and products.
They belong to Apple and are not covered by the MIT licence.

Mac, Mac OS, Mac OS X, iMac, MacBook, Finder and AirPort are trademarks of Apple Inc. Internet Explorer is a trademark of Microsoft. TenLives is not connected
with, or approved by, either of them.
