#!/bin/bash
# usage: hen/dev/build.sh [outdir]  -> builds a copy of src/kernel, never the repo folder itself
# image: docker build -t ps3-ppc64 - < hen/dev/Dockerfile
R=$(cd "$(dirname "$0")/../.." && pwd); B=${1:-$(mktemp -d)}/kernel
rm -rf "$B"; mkdir -p "$(dirname "$B")"; cp -r "$R/src/kernel" "$B"; rm -f "$B"/ds5k.bin "$B"/ds5k_hen.bin "$B"/ds5p.bin
echo "build dir: $B"
docker run --rm -u $(id -u):$(id -g) -v $B:/w -w /w ps3-ppc64 sh -c 'make -k PREFIX=powerpc64-linux-gnu- CC="powerpc64-linux-gnu-gcc -mabi=elfv1 -fno-pie -no-pie -static" ds5k.bin ds5k_hen.bin ds5k_auto.bin xk.bin ds5p.bin check-hen 2>&1 | grep -vE "warning: |^powerpc64|^python3"'
sha256sum "$B"/ds5*.bin "$B"/xk.bin
