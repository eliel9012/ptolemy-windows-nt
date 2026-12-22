#!/usr/bin/env python3
"""add-to-setup.py DRIVERS.IMG: puts build/usbhid.sys on a copy of maciNTosh's driver floppy, so that NT's text-mode setup
offers "USB Keyboard and Mouse" (press S, or E in Portuguese, on the storage screen, once per driver). Needs mtools."""
import pathlib, subprocess, sys, tempfile
image = sys.argv[1]
here = pathlib.Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as folder:
    oem = pathlib.Path(folder, 'TXTSETUP.OEM')
    subprocess.run(['mcopy', '-i', image, '::/TXTSETUP.OEM', oem], check=True)
    text = oem.read_bytes()
    if b'[Files.scsi.usbhid]' not in text:
        end = b'\r\n' if b'\r\n' in text else b'\n'
        for mark, new in ((b'usbadb = "PowerMac General HID & Storage", usbadb', b'usbhid = "USB Keyboard and Mouse", usbhid'),
                          (b'[Config.scsi.usbadb]', end.join((b'', b'[Files.scsi.usbhid]', b'driver = d1, usbhid.sys, usbhid',
                                                              b'', b'[Config.scsi.usbhid]')))):
            if text.count(mark) != 1:
                sys.exit('TXTSETUP.OEM: not the expected one, nothing changed')
            text = text.replace(mark, mark + end + new)
        oem.write_bytes(text)
    subprocess.run(['mcopy', '-o', '-i', image, oem, here.parent / 'build/usbhid.sys', '::/'], check=True)
