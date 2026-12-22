#!/bin/sh
# Runs in the devkitpro/devkitppc container: compile.sh DRIVER.c OUT-DIR EXPORTS-DIR. One C file for each driver (it may include
# others): the functions of a driver share one TOC, and ld does not restore r2 between files.
set -e
P=/opt/devkitpro/devkitPPC/bin/powerpc-eabi-; T=$(dirname "$0")/..; N=$(basename "$1" .c); O=$2
${P}gcc -mcpu=750 -mlittle -mcall-aixdesc -mno-eabi -mno-sdata -msoft-float -mstrict-align -mno-multiple -mno-pointers-to-nested-functions \
    -mtraceback=no -ffixed-r13 -std=gnu11 -O2 -ffreestanding -fshort-wchar -fno-strict-aliasing -fno-asynchronous-unwind-tables \
    -fno-tree-loop-distribute-patterns -Wall -Wextra -Wno-unused-parameter -Werror -I"$T/include" -S -o "$O/$N.raw.s" "$1"
# For a static function GCC puts its code address in the TOC (.name) where the ABI wants its descriptor (name).
# GCC leaves the TOC base to the linker: make it the start of our own section (positive 16-bit offsets).
{ printf '\t.section ".toc","aw"\n.LCTOC1:\n'; sed -e 's/\.section\t"\.got",/.section\t".toc",/' -e 's/_GLOBAL_OFFSET_TABLE_/.LCTOC1/' "$O/$N.raw.s"; } |
    awk '/^\t\.section/ { was = now; now = $2 } /^\t\.previous/ { now = was } /^\t\.(text|data)/ { now = $1 }
         now !~ /got1/ && /^\t\.long[ \t]\.[A-Za-z_]/ && $2 !~ /^\.L[A-Z]*[0-9]/ { $0 = "\t.long " substr($2, 2) } { print }' > "$O/$N.s"
${P}as -mlittle -mppc -o "$O/$N.o" "$O/$N.s"
${P}nm -u "$O/$N.o" | awk '{print $2}' > "$O/$N.undefined"
awk 'FNR == 1 { f = FILENAME } NR == FNR { if (sub(/^__imp_/, "")) want[$1] = 1; else { print "undefined: " $1 > "/dev/stderr"; bad = 1 } next }
     $1 in want { if (f != last) { if (last) print "\t.long 0"; else print "\t.section .idata,\"aw\""; last = f }
                  printf "\t.globl __imp_%s\n__imp_%s:\t.long 0\n", $1, $1; delete want[$1] }
     END { if (last) print "\t.long 0"; for (n in want) { print "in no exports file: " n > "/dev/stderr"; bad = 1 } exit bad }' \
    "$O/$N.undefined" "$T/$3"/*.txt > "$O/$N.imports.s"
${P}as -mlittle -o "$O/$N.imports.o" "$O/$N.imports.s"
for B in 0x10000 0x7f530000; do
    ${P}ld -EL -m elf32lppc --emit-relocs --no-warn-rwx-segments --defsym IMAGE_BASE=$B -T "$T/tools/driver.ld" -o "$O/$N.$B.elf" "$O/$N.o" "$O/$N.imports.o"
done
