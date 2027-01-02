# How TenLives works

Mac OS X 10.0.3 (build 4P13) was only ever released for PowerPC. TenLives turns it into a system that starts by itself on an Intel Mac and runs in 32-bit mode,
with no emulator underneath. It has two halves:

- The kernel is compiled for Intel from Apple's published source.
- Everything above the kernel, from `init` to the Finder, only exists as PowerPC machine code. A translator turns that code into i386 machine code once, on your
  Mac, when you create the installer.

This page explains both, and some of the bugs we had to find. Unless something else is said, the numbers come from builds on a MacBook Air M4 between 25 and 27
December 2026. File names are given so you can read the code next to it.

Contents: [the translator](#the-translator) · [memory](#where-things-sit-in-memory) · [the runtime](#the-runtime) · [Internet Explorer and other CFM
programs](#internet-explorer-and-other-cfm-programs) · [apps you add](#apps-you-add) · [the kernel](#the-kernel) · [starting up](#starting-up) ·
[today's web](#todays-web-in-internet-explorer-5) · [the installer](#making-the-installer) · [what doesn't work](#what-doesnt-work-and-why)

## The translator

`tools/recomp/native`, written in C. It reads Mach-O files and PEF containers (the older Mac format that Internet Explorer uses) and writes finished i386
programs. Your Mac needs no compiler or linker for this.

On the disc it finds 124 libraries (242,459 entry points, 6.6 million instructions) and 641 programs (344,359 functions, 16 million instructions). All of them
together take about four seconds.

An earlier version wrote C and had clang compile it. That needed about 1.3 seconds and 160 MB of memory for every 9,000 instructions, and clang was over 90% of
the time. The present version writes the machine code itself. We tested it by running the old and the new version of each function next to each other, on the
same random registers and memory, and comparing every register, every changed byte and every call.

### Finding the code

A PowerPC program doesn't say where its functions are. The translator (`prog.c`) starts from what is certain: the entry point, exported symbols, and the lists
of C++ constructors. From there it follows every branch and call. Then it adds the likely ones: addresses in exception tables, words in the data that look like
the address of code, and addresses that the code puts together itself with pairs like `lis` / `addi`.

Jump tables are the hard part. A `switch` ends in `mtctr` / `bctr`, a jump to an address that was just loaded from a table. The translator goes back up to 16
instructions from there, works out where the table is and how many entries it has (from the `cmplwi` that guards it), and reads the targets.

Libraries call into each other, so one library can reveal a function in another. They are gone through again until none of them needs a new entry point.

Some code is only reached in ways none of this finds. `cheetah/hints/**/*.roots` lists addresses we found on earlier runs, and the translator treats them like
any other entry point. The files next to them ending in `.cpatch` are our changes, in fewer than 70 places: a C statement that goes in front of one instruction.
None of these files has any of Apple's code in it.

The place has to be exactly right. One of these statements makes the login program start the menu bar clock. It sat in front of the instruction that writes down
"the clock still has to be started", so it looked too early, saw nothing to do, and on a 2015 MacBook Air the clock never came. Moving it down by one instruction fixed it.

### What comes out

This is a small function of our own, `int sum(const int *p, int n)`, as PowerPC code:

```
        cmpwi   r4, 0
        li      r0, 0
        ble     done
        mtctr   r4
loop:   lwz     r9, 0(r3)
        addi    r3, r3, 4
        add     r0, r0, r9
        bdnz    loop
done:   mr      r3, r0
        blr
```

And this is what the translator makes of it. The comments were added by hand.

```
        subl    $12, %esp
        movl    -0x70(%ebp), %eax       ; r4
        movl    $0, -0x80(%ebp)         ; r0 = 0
        testl   %eax, %eax
        jle     done
        movl    %eax, 0x108(%ebp)       ; ctr
        movl    -0x80(%ebp), %esi       ; r0
        movl    -0x74(%ebp), %edi       ; r3
loop:   movl    (%edi), %edx            ; the load ...
        bswapl  %edx                    ; ... turned around
        leal    4(%edi), %edi
        movl    %edx, -0x5c(%ebp)       ; r9
        addl    %esi, %edx
        movl    %edx, -0x80(%ebp)       ; r0
        movl    %edi, -0x74(%ebp)       ; r3
        decl    %eax                    ; bdnz
        movl    %eax, 0x108(%ebp)
        movl    %edx, %esi
        jne     loop
done:   movl    -0x80(%ebp), %eax
        movl    %eax, -0x74(%ebp)       ; r3 = the result
        movl    0x104(%ebp), %edx       ; lr
        movl    %edx, 0x118(%ebp)       ; where it wants to return to
        addl    $12, %esp
        retl
```

The PowerPC has 32 integer registers and i386 has 8, so the PowerPC's live in memory, in a block at the bottom of each thread's stack. `ebp` always points into
it. (It points 128 bytes past the start, so that all 32 integer registers are within reach of the short form of an instruction.) Values are kept in real
registers where that pays off, mostly in loops. Compares are held back until the branch that uses them, so `cmpwi` / `ble` became `testl` / `jle` and the
PowerPC's condition register was never written. The code isn't as good as a compiler's: the stores inside this loop could be left out.

### Byte order

The PowerPC stores numbers with the high byte first, Intel with the low byte first. We don't convert any data. Memory stays the way Mac OS X expects it, and
every load and store of 2, 4 or 8 bytes turns the bytes around, like the `bswapl` above. Pointers are the same numbers in both worlds. That way every file,
preference and message between two translated programs is right without anyone knowing its format. The swap only has to happen at the border to the kernel,
which is an ordinary Intel program.

### Calls, returns and exceptions

A PowerPC function becomes an Intel function that takes nothing and returns nothing: everything is in the block of registers. If a call's target is known, it is
a direct `call`. If it goes through a pointer, a table finds the translation of that address, with a 512-entry cache per thread in front of it. The PowerPC
ignores the low two bits of such an address. We learned that from CoreFoundation, whose data holds 41 function addresses with the lowest bit set.

Returning needs a check. On the PowerPC, `blr` jumps to whatever address is in the link register, and that isn't always the caller. So a translated function
writes down where it wants to return to, and the caller compares that with its own address after each call.

If they differ, it was a C++ exception or a `longjmp`. For exceptions, Apple's own unwinder runs, translated like everything else. It looks through the tables,
restores the registers of the function with the `catch`, and "returns" into the middle of it. The runtime notices the wrong address, runs the code of the
`catch`, and gives up one Intel stack frame after the other until it reaches a caller that did expect this address.

### Atomic operations

The PowerPC has no compare-and-swap. It has `lwarx`, which reads a word and reserves it, and `stwcx.`, which writes only if nobody has touched the word since.
We first made `stwcx.` a compare-and-swap. That is wrong when another thread takes an item off a list and puts the same item back in between: the word is the
same again, but the list behind it isn't. Open Transport's queues are built this way, and Internet Explorer kept crashing with a queue that ran into Open
Transport's own program code. Now every successful `stwcx.` also counts up a sequence number for that word, and a `stwcx.` only succeeds if the number is the
same as at its `lwarx`.

### Multiply-add

The PowerPC's `fmadd` multiplies and adds with a single rounding at the end. SSE2 has no such instruction, and rounding twice gives a different last digit now
and then. So the translated code splits both factors, keeps the exact product as the sum of two numbers, and adds the small part back in at the end. For
extremely large or small numbers it falls back to rounding twice.

## Where things sit in memory

| Address | What |
|---|---|
| `0x00001000` and up | The program, at the addresses it was linked for, and its memory |
| `0x30000000` | The launcher for CFM programs |
| `0xB0000000` | `libs.img`: the translated code of all 124 libraries in one file, followed by the libraries' own memory |
| `0xB9800000` | The translated program, with the runtime in front |
| `0xBFF80000` | The main thread's stack, 512 KB |
| `0xC0000000` and up | The kernel |

At first every program carried its own copy of every library it used. TextEdit was about 170 MB. Now the libraries exist once, in a file of 126 MB that every
program maps at the same address. The code pages are shared, so the second program costs hardly any memory for them, and calls between libraries are direct
calls because all the addresses are known in advance. Normally the connections between libraries are made when a program starts. In `libs.img` they are already
made.

A few programs ask for memory at a fixed address above `0xC0000000`. On a PowerPC Mac that was theirs, on Intel it belongs to the kernel. The runtime moves
those requests down by `0x60000000`.

## The runtime

Every translated program carries the same small runtime (`runtime/`). It stands between translated code and the kernel, with a C library of its own.

`bridge_posix.c` handles the BSD system calls. It turns the arguments and structures around and makes the call. It also reproduces the calling convention: Mac
OS X on PowerPC returns to the next instruction if a call failed, and skips one instruction if it worked.

Mach messages are more work, and Mac OS X uses them for nearly everything. A message between two translated programs has to stay as it is. A message to the
kernel has to be turned around, and only the parts that are numbers: text has to stay. So the runtime needs the layout of every message the kernel understands.
We generated 486 of them from the `.defs` files in the kernel's source.

We had missed five. When a program ends, the kernel sends a notification to those who were talking to it, and these arrived with the port number backwards. The
window server looked for a program with that number and found none, so it kept the program that had quit in its list. Later it followed that list into freed
memory and crashed. The five layouts are now the first lines of `mig_swap_darwin1.h`.

To programs, the processor says it is a PowerPC 750, a G3. That way nothing tries to use AltiVec, the vector unit of the G4, which isn't translated.

## Internet Explorer and other CFM programs

Internet Explorer 5 is a CFM program, a format from the classic Mac OS. The Code Fragment Manager, a part of Carbon, loads it. We leave that alone: the real
Code Fragment Manager runs, translated, and puts the pieces of the program into memory wherever it likes.

The translation was made for one fixed address, though. When a call goes to code that isn't translated there, the runtime compares the eight instructions at
that address with every CFM file it knows, checks 64 more samples spread over the file, and so finds out which file was loaded there. From then on, a call into
the copy goes to the translation of the original (`rt_cfm.c`).

Some code is written by the system while the program runs, such as the small bridges between CFM and Mach-O functions. Those few instructions are interpreted.

Mach-O programs can load CFM files too. QuickTime Player and the Finder do: `QuickTimePowerPlug`, which they need to play an MP3, is one. Until 1.1.7 the translator
put such files only into `LaunchCFMApp`, so everywhere else every calculation with fractions in there was interpreted. On a simulated Mac with a slow processor (a
billion instructions a second), 60% of an MP3's sound arrived in time in QuickTime Player and 45% in the Finder; now it is 93% and 85%. A CFM file can now be
listed for any program (`.libs` in `cheetah/hints`) and is translated with it.

## Apps you add

### Before the installer is made

Apps you give to TenLives are translated on your Mac. If they are CFM programs, as iTunes 1.1 and the first iMovie are, they are translated together with
Internet Explorer, by the same translator, and run just as fast (`added_apps()` in `cheetah/translate.py`). There is room for 24 MB of such code.

At first they went through the smaller translator described below, and that was a mistake. It hands every calculation with fractions to an interpreter, and in
iTunes two functions out of three have at least one instruction of that kind. On our test system, iMovie's window was still white 58 seconds after its code had
started. Now it is complete after 8.

CFM programs are started by a small program of Apple's, `LaunchCFMApp`. Ours (`cheetah/cfmlaunch`) starts the translated one. When that fails, the icon in the
Dock bounces once and nothing else happens, so the reason goes to `/private/var/tmp/cfmlaunch.log`.

### After the installation

An app that was added later has no translation, so the system carries a second, smaller translator (`rt_interp.c`, `rt_xlat.c`, `xlat_emit.c`):

1. An interpreter runs any PowerPC code at once, slowly.
2. A thread in the background turns every function the interpreter has reached into Intel code. The app uses it as soon as it is there.
3. When the app quits, the translations are saved in `/private/var/tmp/ppcx`. The next start uses them.

Interpreted, freshly translated and ready-made code all call each other. A saved function is found by its instructions and not by its address, so it still fits
when the app loads somewhere else or gets an update that leaves this function alone.

When an app is opened for the first time, `tenlives-translate` goes through all of its files first and shows a progress window. That is the same translator,
used ahead of time. It can't find everything, and the interpreter runs the rest.

## The kernel

The disc's kernel is xnu-124.8. The nearest version Apple published is xnu-124.7. It has Intel support in it, from NeXTSTEP and from Darwin, but no Mac OS X
that Apple sold at the time used it. We compile it with today's clang. The changes are in `patches/xnu-124.7`: 688 files, most of them drivers.

### Old bugs

Compiling it was not enough. Some of what we found in the Intel half:

- After a page was brought in from the disk, the handler checked `kr == KERN_SUCCESS && kr == KERN_ABORTED`. That is never true, so the program got a bus error
  even though the page was there. It has to be `||`, and Apple's later kernels have it that way.
- `ubc_getobject()` had no `return`. PowerPC compilers happened to leave the right value in the right register. We found 95 more functions like it.
- Messages about network routes were built in a buffer that holds 256 bytes on PowerPC and 128 on Intel. They didn't fit. The Mac stopped with a panic when a
  program tried to reach a server and there was no network, as on a new installation without Wi-Fi.
- A loop that measures short delays divided by zero on fast processors.
- Reading the time meant asking the timer chip, which took about 2 µs. Internet Explorer asked some 40,000 times a second while it loaded a page. The kernel now
  uses the processor's own counter.
- Two power failures in a row could damage a disk. After the first one, the check at startup repairs the disk and marks it as properly unmounted. The kernel read
  that mark back in and left it on the disk while the disk was in use. After the second failure the check saw the mark and skipped the disk, the list of free
  space was out of date, and new files were written over old ones. `hfs_reload()` now takes the mark away again.
- `sysctl` lets only one program in at a time. Our AirPort commands go through it, and joining a network can take 30 seconds. Until it was done, every other
  program that asked the kernel for anything this way stood still, and the whole Mac showed the beach ball. The AirPort commands no longer take that lock.

### Drivers

10.0 has drivers for the PowerPC Macs of 2001. These are new:

| | |
|---|---|
| USB | EHCI, UHCI, OHCI and xHCI controllers, hubs, disks, keyboards, mice, Apple's multi-touch trackpads |
| Disks | AHCI (SATA), NVMe, IDE, GPT partitions, disk images, FireWire disks |
| Sound | Intel HDA, below Apple's own IOAudioFamily. The 12-inch MacBook from 2015 needs extra work: its chip lists four analog speakers that aren't connected, and the real ones are behind four digital amplifiers with a stream of their own. Nothing there protects the speakers from too much power, so our driver removes the deep bass, never goes above a quarter of the full level, and leaves the two small high-tone speakers off. Someone with that MacBook has confirmed that the speakers work |
| Wi-Fi | Atheros and some Broadcom cards with OpenBSD's drivers, other Broadcom cards with Linux's b43. The BCM4360 and BCM4352 use 2.4 and 5 GHz |
| Ethernet | Broadcom, with OpenBSD's driver |
| Keyboards and trackpads on SPI | On the MacBooks and MacBook Pros from 2015 to 2017 they aren't USB devices. Written after Linux's applespi. The first report from a real one, a 12-inch MacBook from 2015, showed that its firmware cuts the keyboard off before a system starts: the controller worked, but only zeros came back. One pin of the chipset joins it again, and the driver now sets it. The next report showed that this works, and a second mistake, this time ours: a command is followed by four status bytes, and the keyboard has to stay selected until they are read. Our driver let go of it in between. Linux's driver had the same mistake until 2017. With that corrected, the keyboard and the driver greet each other completely on the real MacBook, but no key press arrives yet. We don't know why |

Most of ours don't use interrupts. They look at the hardware at short intervals, because the kernel doesn't know how a modern Mac's interrupt lines are
connected. A USB keyboard tells the system that it is an Apple keyboard on the ADB port. With PC key codes, keys arrived in the text field and no letters came
out.

The Wi-Fi drivers sit behind the interface of the original AirPort driver, so the AirPort menu and Internet Connect still work. But Apple's side turns every
password into a WEP key. A hook in the function that joins a network passes the password on as it was typed, and our driver uses it for WPA2.

One Wi-Fi bug looked like a bad password: the Mac logged in 650 times in two minutes. The network had two access points on one channel. Each time the Mac logged
in at one, the other said goodbye to it, and OpenBSD's code obeyed a goodbye from any access point.

Another one looked the same and wasn't our bug at all. A 2015 MacBook Air found a network and never got in. Its log showed that the router had received most
of the requests and that every answer was "unspecified failure". A phone's hotspot let the same Mac in. Some routers want a Mac that can use 5 GHz to do so, and
ours only offered 2.4 GHz. We can't look into the router, so that reason is a guess, but these things changed:

- The card searches both bands. If a network is on both, 5 GHz is tried first, and after a refusal the other band.
- Radar uses some of the 5 GHz channels as well. There the card only listens, until it has heard a base station.
- A base station is asked up to ten more times, 0.3 seconds apart, because some ignore the first requests.
- After three failed logins the card rests for 30 seconds. Before, it kept changing channels for as long as the network refused it.

### The screen

Programs draw pixels with the PowerPC's byte order, and the graphics chip wants Intel's. So programs get a picture in ordinary memory instead of the real one.
About 60 times a second, a kernel thread looks at which pages of it were written to (the processor marks them), and copies the changed pixels to the screen with
their bytes turned around. The graphics chip does nothing but show the picture. That is why there is no acceleration.

A Retina screen has twice as many pixels in each direction, and 10.0 knows nothing of that: on a 13-inch MacBook Pro everything came out at half its size. There
the loader reports half the width and half the height, and the copying thread writes each pixel as a square of four. The kernel's text screen does the same with
its letters. The loader goes by the sizes that Apple built in, from the 12-inch MacBook's 2304 x 1440 up to 5120 x 2880, and treats a 4K display the same way. A
line `retina=0` or `retina=1` in `boot.txt` decides for any other screen.

### Memory

This kernel wants its physical memory as one piece, mapped one to one, and has room for 512 MB of it. Programs can use more: the boot loader gives them the
longest free stretch of memory between 512 MB and 4 GB, up to 2.5 GB, and the second longest goes to a disk cache. The first version took the stretch right
after 512 MB. On the 2011 MacBook Pro the firmware keeps a few pages at 1 GB for itself, so the stretch ended there and programs had 192 MB. Now they have 1195
MB.

Memory above 4 GB is used as a cache for the disk and for swapping. A 32-bit kernel can't address it directly, so it looks at it through windows of 4 MB.

## Starting up

`cheetah/efi/loader.c` is a 64-bit EFI program. This kernel expects a PC with a BIOS, so the loader prepares one:

1. It reads its settings and the kernel from the drive, and picks a screen mode with 32 bits per pixel.
2. It works out which memory is free.
3. It leaves EFI and puts the interrupt hardware into the state a computer of 2001 would have it in.
4. It copies the kernel to the address it was made for and leaves the old boot structure at `0x11000`.
5. It switches the processor from 64-bit to 32-bit mode, turns paging off, and jumps.

It also tells the kernel which volume to start from. It uses values from the volume's header for that, because the kernel numbers disks in the order it finds
them.

If that volume doesn't turn up, the kernel says so, lists the disks it sees, and goes on as soon as the volume is there. Up to version 1.0.1 it gave up after 45
seconds and took the second partition of the first disk, on most Macs a part of the internal one. It couldn't use that, so it asked the network for a start disk,
and `bootp: sending request` went on for ever.

Version 1.0 didn't start on Macs with OpenCore Legacy Patcher when Cheetah was chosen in OpenCore's menu. It said that `mach_kernel` was not found, and the file
was there. OpenCore puts itself between a boot loader and the firmware's `HandleProtocol`, and looks into every file with "kernel" in its name. Our loader is a
64-bit program, so OpenCore expected a 64-bit kernel, found a 32-bit one, and answered "not found". Since 1.0.1 the loader gets the volume with `OpenProtocol`,
which OpenCore leaves alone. Apple's own start-up menu (Option key) never had the problem, because OpenCore isn't running then.

## Today's web in Internet Explorer 5

Internet Explorer 5 knows HTML 4 and a little CSS, and none of its encryption is accepted by websites any more. WebBridge (`webbridge/`) is a proxy that runs on
the same Mac, and Explorer gets every page through it.

It fetches the page with TLS 1.2 (BearSSL) and checks the certificate. If the page is made by JavaScript, the scripts run in QuickJS-ng, in a process of their
own, with a small browser environment around them (`engine/browser.js`). WebBridge then does the layout itself, including flexbox and grid, and sends Explorer a
simple page in which every piece of text and every picture has a fixed position. Rounded corners and colour gradients are sent as pictures, and WebP and SVG are
converted to JPEG or PNG.

For the text to fit, it has to be measured with the fonts it will be drawn in, and Explorer has to draw it that way. An add-on (`text/ie_text.c`) replaces 21 of
QuickDraw's text functions inside Explorer for that.

An `https://` address typed into Explorer can't work like that, because Explorer insists on its own encrypted connection, with SSL 3 at best. The kernel sends
those connections to WebBridge as well, and WebBridge speaks SSL 3 with Explorer, with a certificate made on this Mac. SSL 3 is broken by today's standards, but
it never leaves the Mac. The connection to the website is TLS 1.2.

This is slower than a real browser, big web apps mostly don't work, and pages can look wrong.

## Making the installer

The app runs `cheetah/release/build_release.py`. It reads the disc, joins the kernel and the drivers, translates everything, and packs the result: without added
apps about 1,700 files, 1.1 GB, of which 644 are translated programs. With the downloads and the welcome film, this took 53 seconds and at most 389 MB of memory
on 25 December. We aim for under two minutes on Apple silicon, five on Intel, and 512 MB on both.

### Packing

The files were packed with LZMA first, which makes them small and takes a lot of work: 48 seconds with two slow processor cores. Now it is LZ4, one second for the
same files. The archive grew from 610 to 827 MB, which costs about 7 seconds when it is written to a USB 2.0 drive. macOS has LZ4 built in, and for Cheetah
`tlinstall.c` has its own unpacker. It is about 20 lines long, and we fed it 954 damaged pieces to see that it never leaves its buffers.

Every file is read once. It is packed, and its checksum is made, in the same go.

### Building on Big Sur

The same tools don't do the same thing on every macOS. Two of them cost us a morning:

- `xattr` is a compiled program on macOS 27 and a Python script on Big Sur, where starting it takes a quarter of a second. We started it once for every file of an
  added app, and the packing stood still for over nine minutes. Now the build asks the system directly.
- `sips` turns a PDF into a picture. On macOS 27 it uses 72 dots per inch, on Big Sur 150. The pictures for the volume and brightness display came out twice as big,
  and the kernel refused them. `tools/lionart/lion_art.py` now draws them itself.

### Licences

The kernel is joined on your Mac for a legal reason: Apple's licence and the GPL of the Linux drivers don't allow one finished program with both in it to be
passed on. [NOTICE.md](../NOTICE.md) has the details.

### Installing

The installer is Apple's own, translated. It installs Apple's packages from your disc. After that, our `tlinstall` puts the translated programs in place and
compares about 33,000 files, folders and links with the lists in Apple's packages. `tlinstall TARGET ARCHIVE --check` does only the comparison and changes
nothing, which shows whether files on an installed Mac are damaged.

Two old rules got in the way. Apple's Installer greyed out every internal disk above 8 GB, because our kernel had told it that it was running on a beige Power
Mac G3, whose firmware can't start from anything beyond that. And Mac OS X ignores who owns the files on an external disk, so an installation on a USB drive
came out with every file belonging to nobody. The installer now switches that on first.

### Disks of a newer Mac OS X

At every start Apple's `autodiskmount` asks `fsck_hfs -q` about each Mac OS Extended volume. If a volume wasn't shut down cleanly, it runs `fsck_hfs -y` on it and
answers no other program until that is finished. In a test with 300,000 files, Disk Utility waited 43 seconds for the first answer, on a fast disk, with an empty list and the spinning wheel.

The repair is also wrong for such disks. The program is from 2001, before journaling, and it takes some of what newer systems write for damage. A disk that today's
`fsck_hfs` called OK had faults afterwards. Versions 1.0 and 1.0.1 did this. Now the quick check calls a journaled volume clean, so nothing is repaired. The kernel
still refuses to mount it, and the newer system puts it right the next time it starts. Disk Utility can still erase it.

### The welcome film

Enlarging the welcome film is optional. Two small neural networks, made for this one film, enlarge it from 400×300 to 800×600 and double its frame rate. They
run on your Mac, on the film from your disc.

## New versions of the app

When TenLives is opened, and whenever it comes back to its first screen, it reads `updates/app-1.txt` from this repository: the newest version, the size and SHA-256
of its zip, and its new features. GitHub sees an ordinary download. The app sends nothing about the Mac.

The file ends with an ECDSA P-256 signature, and the app has the public key. It ignores a list that isn't signed with our key, so changing a file on GitHub isn't
enough to send out a program.

A new version is only offered on the first screen, never while a disk is being made. After **Update**, the app downloads the zip next to itself, on the same disk,
compares its SHA-256, unpacks it and checks the code signature. Then the two apps change places with one system call (`renamex_np` with `RENAME_SWAP`), so there is
a complete TenLives in the folder at every moment. The app quits, and a small shell command deletes the old version and opens the new one.

An app opened straight from Downloads runs from a read-only copy that macOS makes (App Translocation). The updater asks the system for the original place and replaces
the app there. If it can't write to that folder, it says so and changes nothing.

## What doesn't work, and why

| | |
|---|---|
| Graphics acceleration | It would need a driver for each graphics chip. Apple's drivers for 10.0 are for PowerPC Macs with the chips of 2001. |
| More than one processor core | The Intel half of this kernel never starts the others. |
| The first Intel Macs, with 32-bit EFI | The boot loader is a 64-bit program, and there is no 32-bit version of it yet. |
| Macs with a T2 chip | The T2 stands between the processor and the internal disk, keyboard and sound, and our drivers don't know how to talk to it. |
| Deep sleep | Not written yet. The screen goes dark, but the Mac stays on. |
| Bluetooth | Mac OS X 10.0 has none. |
| Programs that need AltiVec | They stop with a message. |

The [README](../README.md#supported-macs) lists the Macs it has been tried on, and the [table of folders](building.md#where-things-are) says where to find each part
in the source.
