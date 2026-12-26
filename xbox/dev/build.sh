#!/bin/bash
# usage: xbox/dev/build.sh [outdir]  -> builds a copy of xbox/, never the repo folder itself
# image: docker build -t ps3-psl1ght-045c225 - < xbox/dev/Dockerfile
set -e
R=$(cd "$(dirname "$0")/.." && pwd); B=${1:-$(mktemp -d)}/xbox
rm -rf "$B"; mkdir -p "$B"; cp -r "$R/src" "$R/stub" "$R/Makefile" "$B"
mkdir "$B/kernel"; cp "$R/../hen/ds5k_hen.bin" "$R/../hen/xk.bin" "$B/kernel"
docker run --rm -u "$(id -u):$(id -g)" -v "$B:/xb" -w /xb ps3-psl1ght-045c225 sh -c 'make && prxgen check padharbor.prx'
sha256sum "$B/padharbor.sprx"
