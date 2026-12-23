# Windows NT 4.0 for PowerPC on Ptolemy

[Ptolemy](https://github.com/dadanobel/ptolemy) is a PowerPC Mac emulator for Apple silicon. With the changes in this
repository, and the ARC firmware of [maciNTosh](https://github.com/Wack0/maciNTosh), it also installs and runs
Windows NT 4.0 Workstation for PowerPC, with new drivers for sound, network, accelerated video and USB input.

![The Windows NT 4.0 desktop in Ptolemy](screenshots/desktop.png)

**This is an experiment, and not part of either project.** Everything here was tested in Ptolemy only, with the
Brazilian Portuguese NT 4.0, on one Mac. None of the drivers has run on a real Mac yet; an iMac G3 is the next target.

**No Microsoft files are here:** no NT, no disk image, no product key. You need your own NT 4.0 CD with the `PPC` folder.

## What works

| | State in Ptolemy |
|---|---|
| Installation | From the CD to the desktop, on a FAT partition under 2 GB |
| Keyboard and mouse | USB, straight on the controller or behind a hub, plugged and unplugged while NT runs; or ADB |
| Sound | Playback, 4 to 48 kHz. No mixer and no recording |
| Network | GMAC Ethernet with TCP/IP: DHCP, DNS, HTTP |
| Video | Accelerated 2D on the Radeon and on a Rage 128, at the firmware's resolution, 32 bits. No DirectDraw or 3D |
| Restart, shut down, clock | Yes |

NT runs in Ptolemy's interpreter, not in its ARM64 translator, because NT is little-endian. It is usable, not fast.

### Video

Operations per second, measured in NT with `drawtest`. "Before" is maciNTosh's framebuffer driver. The gain is that of
the emulator, where the processor is interpreted; on a real Mac it will be another.

| Operation | Before | Radeon | Rage 128 |
|---|---:|---:|---:|
| Fill 500×400 | 6 | 3098 | 2782 |
| Scroll 600×400 | 7 | 8656 | 9178 |
| Line of 75 letters | 157 | 361 | 366 |
| Picture 200×200 | 43 | 125 | 130 |

The test scene comes out identical to the old driver's, pixel by pixel, on both chips.

<p>
  <img src="screenshots/drawing-test.png" width="49%" alt="The drawing test scene">
  <img src="screenshots/display-driver.png" width="49%" alt="NT's display settings with the ATI Rage 128 / Radeon driver">
</p>

### Games

The PowerPC NT CD has native versions of 3D Pinball, Solitaire, Minesweeper and FreeCell. Pinball and Solitaire were
tried: they play, Pinball with sound.

<p>
  <img src="screenshots/pinball.png" width="49%" alt="3D Pinball: Space Cadet, native PowerPC">
  <img src="screenshots/solitaire.png" width="49%" alt="Solitaire">
</p>

### x86 programs

NT for PowerPC has its own 486 emulation for DOS and 16-bit Windows programs. 32-bit x86 programs do not run: NT says
that the file is valid, but for another type of machine.

<p>
  <img src="screenshots/opera.png" width="49%" alt="Opera 3.60 for Windows 3.1 on the web">
  <img src="screenshots/winrar.png" width="49%" alt="RAR 1.54 for Windows">
</p>
<p>
  <img src="screenshots/qbasic.png" width="49%" alt="QBasic">
  <img src="screenshots/win32-x86-refused.png" width="49%" alt="NT refuses a 32-bit x86 program">
</p>

*Opera 3.60 for Windows 3.1, RAR 1.54 for Windows, QBasic, and a 32-bit x86 program refused.*

## What is here

- `patches/ptolemy.patch`, for Ptolemy `38e5607`: the interrupt endianness bit kept by `rfi`, an ADB keyboard and mouse
  (`--adb`), a USB hub (`--usb-hub`), a clock in local time (`--rtc-local`) and a Rage 128 for 2D (`--radeon-id 5046`).
- `patches/macintosh.patch`, for maciNTosh `f3ea80d`: builds with GCC 16, finds Ptolemy's ADB, and keeps a USB keyboard
  alive behind a hub.
- `drivers/`: the NT drivers, written from scratch in C, and the tools that build them with GCC, without Microsoft's
  compiler or DDK. See [drivers/README.md](drivers/README.md).

| Driver | For |
|---|---|
| `usbhid` | USB keyboards and mice on OHCI controllers, hubs included |
| `gmac` | UniNorth's GMAC Ethernet |
| `screamer` | Screamer sound |
| `atymini`, `atydisp` | ATI Rage 128 and Radeon |

The HAL and the disk driver are still maciNTosh's binaries, from its releases.

## Building

You need an Apple silicon Mac with Xcode, Docker, Python 3, `xorriso` and `mtools`, and Ptolemy installed in
`/Applications` (for its OpenBIOS). In a clone of this repository:

```bash
git clone https://github.com/dadanobel/ptolemy && git -C ptolemy checkout 38e5607 && git -C ptolemy apply ../patches/ptolemy.patch
git clone https://github.com/Wack0/maciNTosh && git -C maciNTosh checkout f3ea80d && git -C maciNTosh apply ../patches/macintosh.patch
```

```bash
(cd ptolemy && sh tools/build-optics.sh)
```

```bash
docker run --rm -v "$PWD/maciNTosh:/src" -w /src devkitpro/devkitppc bash -c 'export PATH=$DEVKITPPC/bin:$PATH; mkdir -p arcloader_unin/build arcunin/build; make -C baselibc && make -C arcunin/baselibc && make -C arcloader_unin && make -C arcunin'
```

```bash
cd drivers && for d in usbhid gmac screamer atymini; do sh build.sh $d; done; sh build.sh atydisp dll
```

Then take the CD image from maciNTosh's 0.03 release for `mac99`, add the USB driver to its driver floppy, and put the
new firmware in it. The release itself does not start in Ptolemy.

```bash
xorriso -osirrox on -indev nt_arcfw_mac99.iso -extract / RELEASE && chmod -R u+w RELEASE
```

```bash
python3 drivers/usbhid/add-to-setup.py RELEASE/drivers.img && tools/make-firmware-iso.sh RELEASE maciNTosh firmware.iso
```

## Installing NT

1. Make an empty disk image of 2 GB (`mkfile -n 2g nt.img`) and start it: `tools/run-nt.sh ptolemy nt.img firmware.iso`.
2. In the firmware's menu: *Run firmware setup*, *Repartition disk for NT installation*. **It erases that disk.** Keep
   NT's partition under 2 GB.
3. Change the CD to the NT CD, choose *Run a program* and enter `cd:\ppc\setupldr`.
4. At the storage screen press S (E in the Portuguese NT) and add, one at a time: *Mac I/O IDE Controller*,
   *PowerMac General HID & Storage* and *USB Keyboard and Mouse*. Choose *Open Firmware Frame Buffer* as the display.
   maciNTosh's README has the details of this part.
5. Format NT's partition as FAT. **Leave the other partitions alone:** they hold the firmware.
6. In the installed NT, add the other drivers: `gmac` from the Network control panel (*Have Disk*), the display driver
   with `atymini/install.bat`, the sound driver with `screamer/screamer.reg`.

The firmware CD must be in the drive at each start.

## Dual boot with Mac OS 9

Rehearsed in Ptolemy on one 8 GB disk with Mac OS 9.2.1 and NT 4.0: three rounds of starting, using and shutting down
each system. Neither changed a sector of the other's partition, nor of the firmware's. Not tested on a real Mac.

1. In *Repartition disk for NT installation*, ask for a Mac partition too. **It erases the disk.**
2. Install Mac OS 9 first. In its installer choose the Mac partition as the destination and, under *Options*, turn off
   *Update Apple Hard Disk Drivers*: the disk has drivers that maciNTosh patched.
3. Install NT as above. It shows the Mac partition as unknown; do not delete or format it.

`patches/macintosh.patch` makes the firmware's partition `Apple_Bootstrap` when there is a Mac partition. As
`Apple_HFS`, Mac OS 9 mounted it and cleared its blessed folder, which Open Firmware needs to start it.
In Ptolemy, NT still starts from the firmware CD: its OpenBIOS does not read that partition.

## Known problems

- Without `--network-gmac`, NT reports at startup that a service or driver failed: it is the network driver without its card.
- While 3D Pinball runs, the Start button and the desktop's icons may stay unpainted; they come back when it closes.
- Only one resolution: the firmware's.
- USB disks do not work in NT.
- Internet Explorer 2.0 sends no `Host` header, so most sites, and Ptolemy's web gateway, refuse it. Opera 3.60 works.

## Credits and licence

Ptolemy is by dadanobel and maciNTosh is by Rairii (Wack0); without them none of this would exist. The changes and the
drivers here were written with Claude, Anthropic's AI model.

GPL-2.0-or-later for the Ptolemy patch and the drivers; the maciNTosh patch follows maciNTosh's GPL-2.0. See
[LICENSE](LICENSE). Windows NT is a trademark of Microsoft. This project has no link with Microsoft, Apple, ATI, Opera
or RARLAB.
