#!/bin/sh
# Builds the payloads at a test address and runs them under qemu-ppc64.
# Needs powerpc64-linux-gnu-gcc (ELFv1 capable), qemu-ppc64, make, python3, gawk;
# or a container image with them: IMAGE=<name> tests/hen/run.sh
# Optional argument: a memory dump of LV2 4.93 CEX, for the test of xk.bin.
set -e
[ -z "$1" ] || set -- "$(realpath "$1")"
cd "$(dirname "$0")/../.."
if [ -n "$IMAGE" ]; then
	[ -z "$1" ] || D="-v $(realpath "$1"):/lv2.bin:ro"
	exec docker run --rm -v "$PWD:/src:ro" $D -w /src "$IMAGE" sh tests/hen/run.sh ${1:+/lv2.bin}
fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/src"; cp -r src/kernel "$T/src/kernel"
B=-DDS5K_BASE=0x1000000000ULL
GCC="powerpc64-linux-gnu-gcc -mabi=elfv1 -fno-pie -no-pie -static"
rm -f "$T"/src/kernel/ds5*.elf "$T"/src/kernel/ds5k*.bin "$T"/src/kernel/ds5p.bin "$T"/src/kernel/xk.*[fn]
make -s -C "$T/src/kernel" PREFIX=powerpc64-linux-gnu- CC="$GCC $B -DGUARD_TEST" ds5k.bin ds5k_hen.bin ds5k_auto.bin ds5p.bin xk.bin >"$T/log" 2>&1 || { cat "$T/log"; exit 1; }
$GCC $B -DDS5K_HEN -O1 -Wall -Wno-unused-function -o "$T/t" tests/hen/test_payload.c
$GCC $B -DDS5K_HEN -O1 -Wall -Wno-unused-function -Wno-clobbered -o "$T/g" tests/hen/test_guard.c
$GCC $B -DDS5K_HEN -O1 -Wall -Wno-unused-function -o "$T/x" tests/hen/test_xk.c
echo "== control: CFW payloads"
qemu-ppc64 "$T/t" control "$T/src/kernel/ds5k.bin" "$T/src/kernel/ds5p.bin"
echo "== HEN payload"
qemu-ppc64 "$T/t" hen "$T/src/kernel/ds5k_hen.bin"
echo "== safety switch"
qemu-ppc64 "$T/g" "$T/src/kernel/ds5k_auto.bin"
echo "== Xbox kernel part"
qemu-ppc64 "$T/x" "$T/src/kernel/xk.bin"
[ -z "$1" ] || qemu-ppc64 "$T/x" "$T/src/kernel/xk.bin" "$1"
