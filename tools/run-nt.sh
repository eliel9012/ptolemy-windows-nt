#!/bin/sh
# run-nt.sh PTOLEMY DISK.img FIRMWARE.iso [more options]: Windows NT with USB keyboard and mouse, sound, network and
# the accelerated Radeon. PTOLEMY is the patched and built source folder; OpenBIOS comes from the installed Ptolemy.
set -eu
P=$1; D=$2; I=$3; shift 3
export OPTICS_2D_CONTRACT=1 PT_EDID_MODE=1024x768
exec "$P/build/ptolemy-engine" --rom "${ROM:-/Applications/Ptolemy.app/Contents/Resources/openbios-ppc}" \
  --radeon-fast --radeon-id 4966 --vram-mb 64 --cpu 7400 --ram-mb 512 --disk "$D" --cd "$I" --nvram "$D.nvram" \
  --of 'auto-boot?=true' --of 'boot-command=boot cd:,\\:tbxi' --rtc-local --usb-hub \
  --network-user --network-gmac --window "$@"
