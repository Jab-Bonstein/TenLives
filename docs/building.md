# Building TenLives from source

Most people don't need this: the finished app is on the [Releases](../../../releases) page.

## What you need

- A Mac with Xcode (the app is built with Swift; the Command Line Tools alone have no `actool` for its pictures)
- About 3 GB of free space and an internet connection the first time

You don't need a Mac OS X disc to build the app. You need one to use it.

## Build

```sh
zsh build.sh
```

The finished app is `TenLives/build/release/TenLives.app`, for Apple silicon and Intel, macOS 11 Big Sur and later.

| Step | What happens |
|---|---|
| Sources of others | `tools/fetch_sources.sh` downloads Apple's kernel source and a few libraries, checks each one, and puts our patches on the kernel |
| Helpers for the kernel | Apple's own small build tools, compiled for this Mac |
| Kernel | xnu-124.7 for Intel, with today's clang; its extension linker comes from cctools-573.1 |
| ffmpeg, unar | Our small builds of both, without GPL parts |
| TenLives' own programs | `cheetah/release/make_prebuilt.py`: the translator, the runtime, WebBridge, the menus and so on |
| The kit | `cheetah/release/make_kit.py`: everything the app needs, and only what may be passed on |
| The app | `TenLives/build_app.sh` |

To work on the app alone, open `TenLives/TenLives.xcodeproj`. It looks for the kit inside its own bundle, so use `build_app.sh` for anything that builds an installer.

The boot loader (`cheetah/efi/BOOTX64.blank.EFI`) is the only compiled file in the repository, because Apple's tools can't link EFI programs. With LLVM's `lld` installed,
`cheetah/efi/build.sh` makes it again from `loader.c`.

## Where things are

| Folder | What is in it |
|---|---|
| `TenLives` | The Mac app (SwiftUI) |
| `cheetah/release` | What the app runs: reads the disc, translates, packs, makes the installer, writes the drive |
| `tools/recomp/native` | The translator: PowerPC programs in, Intel programs out |
| `runtime` | What every translated program carries: byte order, system calls, Mach messages |
| `cheetah/translate` | The smaller translator that runs inside Mac OS X, for apps you add later |
| `cheetah/hints` | What the translator can't work out by itself, and our changes to single functions |
| `cheetah/efi` | The boot loader |
| `patches/xnu-124.7` | The kernel: Intel support, and drivers for USB, disks, sound, Wi-Fi, Ethernet, keyboards and trackpads |
| `webbridge` | Today's web for Internet Explorer 5 |
| `cheetah/menus`, `hudart`, `loginwatch`, `remote`, `setup` | Small programs of ours that run inside Mac OS X |
