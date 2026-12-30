#!/bin/sh
# Writes patches/simavr-*.patch from a simavr with edits in it.
#
# Edit a copy of your own: CMake throws away what is changed in the one it
# fetches. In a folder outside this repository:
#
#   git clone https://github.com/buserror/simavr.git && cd simavr
#   git checkout <the GIT_TAG of CMakeLists.txt>
#   for p in <here>/patches/simavr-*.patch; do git apply --whitespace=nowarn "$p"; done
#   ...edit...
#   <here>/tools/make-patches.sh .
set -eu
src=${1:?usage: tools/make-patches.sh <folder of the edited simavr>}
patches=$(cd "$(dirname "$0")/../patches" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cd "$src"

# Each patch and its files, under simavr/sim/.
list="
acomp avr_acomp.c avr_acomp.h
adc avr_adc.c avr_adc.h
core sim_core.c
eeprom avr_eeprom.c
extint avr_extint.c
flash avr_flash.c
interrupts sim_interrupts.c sim_interrupts.h
io sim_io.c
watchdog avr_watchdog.c
ioport avr_ioport.c avr_ioport.h
"

known=$(echo "$list" | awk '{ for (i = 2; i <= NF; i++) print "simavr/sim/" $i }')
for file in $(git diff --name-only HEAD); do
    echo "$known" | grep -qx "$file" || { echo "$file is in no patch: add it to the list" >&2; exit 1; }
done

echo "$list" | while read -r name files; do
    [ -n "$name" ] || continue
    set --
    for file in $files; do set -- "$@" "simavr/sim/$file"; done
    git diff --no-color HEAD -- "$@" > "$out/simavr-$name.patch"
    [ -s "$out/simavr-$name.patch" ] || { echo "no edits for $name: were the patches applied?" >&2; exit 1; }
done

rm -f "$patches"/simavr-*.patch
cp "$out"/simavr-*.patch "$patches"/
