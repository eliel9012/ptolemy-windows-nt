#!/bin/sh
# build.sh DRIVER: DRIVER/DRIVER.c to build/DRIVER.sys, checked. Needs docker and python3.
# build.sh DRIVER dll: a display driver, build/DRIVER.dll, which may call only WIN32K.SYS (exports-display).
# build.sh PROGRAM exe: a window program, build/PROGRAM.exe (exports-user).
# DRIVER/DRIVER.rcdata, if there: the numbers of its resource 1.
set -e
cd "$(dirname "$0")"; mkdir -p build
X=${2:-sys}; E=exports; [ "$X" = dll ] && E=exports-display; [ "$X" = exe ] && E=exports-user
docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/w" -w /w devkitpro/devkitppc:latest sh tools/compile.sh "$1/$1.c" build $E
R=; [ -f "$1/$1.rcdata" ] && R=$1/$1.rcdata
for B in 0x10000 0x7f530000; do python3 tools/elf2nt.py "build/$1.$B.elf" $E "build/$1.$B.sys" $R; done
python3 tests/test_driver.py "build/$1.0x10000.sys" "build/$1.0x7f530000.sys"
cp "build/$1.0x10000.sys" "build/$1.$X"
