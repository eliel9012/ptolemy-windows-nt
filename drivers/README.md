# Windows NT 4.0 PowerPC drivers

`sh build.sh hello` compiles `hello/hello.c` to `build/hello.sys` with the GCC of the `devkitpro/devkitppc` container, and
checks it. Needs docker and python3; no Microsoft compiler or DDK.

- `include/ntppc.h`: the kernel interface, written for these drivers. Call kernel functions by their names; each one needs
  a `#define` and an `NTIMPORT` there. A 64-bit argument needs explicit padding (see `KeSetTimer`).
- `tools/compile.sh`: GCC with descriptors and a TOC (`-mcall-aixdesc -mlittle`), and two corrections to its assembly.
- `tools/elf2nt.py`: linked ELF to PE: imports, relocations, `.pdata`, checksum.
- `tests/test_driver.py`: relocates the image to a second address and compares it with one linked there; checks that no code
  address stands where NT expects a descriptor.
- `exports/`, `exports-display/`, `exports-user/`: exported names, from the NT 4.0 (1381) binaries and the maciNTosh HAL.

Drivers: `hello` (the toolchain's test), `gmac` (NDIS 3 miniport for UniNorth's GMAC Ethernet, with its `oemsetup.inf` for the
Network control panel; tested in Ptolemy only, with `--network-user --network-gmac`) and `screamer` (wave output for the Core99 Power Macs' Screamer sound chip; tested in
Ptolemy only; no mixer or recording). `tests/pcm_test.c` runs its sample conversion on the host; `tests/compare_dump.py` compares
Ptolemy's `PT_AUDIO_DUMP` with the WAV that NT played.

`atymini` and `atydisp` are the accelerated display driver for the ATI Rage 128 and Radeon (32 bits, the firmware's
resolution): `sh build.sh atymini`, `sh build.sh atydisp dll`, then copy both with `atymini/install.*` to one folder and
run `install.bat` in NT. `remove.bat` goes back to NT's own driver. Tested in Ptolemy only: `--radeon-id 5046` (Rage 128) or
`OPTICS_2D_CONTRACT=1` in the environment (Radeon). `drawtest` (`sh build.sh drawtest exe`) draws one scene with every kind of
operation, which must be the same with every driver, and measures the common ones (`c:\draw.txt`).

`usbhid` is for USB keyboards and mice on the Macs' OHCI controllers, hubs included (the iMac's mouse plugs into its keyboard).
Install it with `usbhid/install.*`, or put it on the driver floppy with `usbhid/add-to-setup.py` to install NT with a USB
keyboard only; that needs firmware with the `OHCI_STALE_INTERRUPTS` correction in `usbohci.c`. Ctrl+Alt+Backspace is
Ctrl+Alt+Del, F13 is PrtSc and Help is Insert, as small Mac keyboards lack those keys. `tests/hid_test.c` tests its
report code on the host. Tested in Ptolemy only, with and without `--usb-hub`. `inputtest` (`sh build.sh inputtest exe`) shows every
key, button and wheel step that NT delivers.

A driver is one C file (it may include others): its functions share one TOC. No structured exception handling (`__try`).
To install by hand: copy the `.sys` to `system32\drivers`, import a `.reg` like `hello/hello.reg`, restart, `net start`.
