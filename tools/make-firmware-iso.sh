#!/bin/sh
# make-firmware-iso.sh RELEASE_FOLDER MACINTOSH OUT.iso
# A bootable CD image from the files of a maciNTosh "mac99" release and the two stages built from the patched source.
# Needs xorriso.
set -eu
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cp -R "$1/" "$T/"; chmod -R u+w "$T"
cp "$2/arcloader_unin/stage1.elf" "$2/arcunin/stage2.elf" "$T/"
rm -f "$3"
xorriso -as mkisofs -quiet -V NT_arcfw -r -J -hfsplus -apm-block-size 2048 \
  -hfsplus-file-creator-type chrp tbxi /System/BootX -hfs-bless-by p /System -o "$3" "$T"
