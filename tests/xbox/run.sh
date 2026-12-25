#!/bin/sh
# Runs the Xbox plugin's protocol and pad code on the PC.  Needs gcc.
# usage: tests/xbox/run.sh [kernel dump]
set -e
cd "$(dirname "$0")"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CC="gcc -g -fsanitize=address,undefined -Wall -Wno-misleading-indentation -Wno-parentheses -Ifake -I../../xbox/src"
$CC -o "$T/gip" test_gip.c ../../xbox/src/gip.c
$CC -o "$T/pad" test_pad.c ../../xbox/src/vpad.c ../../xbox/src/padtype.c
$CC -o "$T/rumble" test_rumble.c ../../xbox/src/rumble.c
$CC -o "$T/p256" test_p256.c ../../xbox/src/p256.c
gcc -O2 -Wall -Ifake -I../../xbox/src -c -o "$T/p256.o" ../../xbox/src/p256.c
$CC -o "$T/ble" test_ble.c ../../xbox/src/ble.c "$T/p256.o"
"$T/gip"
"$T/p256"
"$T/ble"
"$T/rumble"
"$T/pad" "$@"
