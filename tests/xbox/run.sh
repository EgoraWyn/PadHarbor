#!/bin/bash
# Runs the Xbox plugin's code on the PC, tests side by side.  Needs gcc.
# usage: tests/xbox/run.sh [kernel dump]
[ -z "$1" ] || set -- "$(realpath "$1")"
cd "$(dirname "$0")" || exit 1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
S=../../xbox/src
CC="gcc -g -fsanitize=address,undefined -Wall -Wno-misleading-indentation -Wno-parentheses -Ifake -I$S"
gcc -O2 -Wall -Ifake -I$S -c -o "$T/p256.o" $S/p256.c || exit 1
test_() { n=$1; shift; { $CC -o "$T/$n" "$@" && "$T/$n" "${ARG[@]}" && touch "$T/$n.ok"; } > "$T/$n.log" 2>&1; }
ARG=()
test_ gip test_gip.c $S/gip.c &
test_ rumble test_rumble.c $S/rumble.c &
test_ p256 test_p256.c $S/p256.c &
test_ ble test_ble.c $S/ble.c "$T/p256.o" &
test_ bt -DBT_TEST -Wno-unused test_bt.c $S/{usb,bt,gip,rumble,ble}.c "$T/p256.o" &
test_ start -Wa,-I../../hen test_start.c $S/start.c $S/kernel_parts.S &
ARG=("$@"); test_ pad test_pad.c $S/vpad.c $S/padtype.c &
wait
r=0
for n in gip rumble pad start p256 ble bt; do
	echo "== $n"; cat "$T/$n.log"; [ -f "$T/$n.ok" ] || { echo "FAILED"; r=1; }
done
exit $r
