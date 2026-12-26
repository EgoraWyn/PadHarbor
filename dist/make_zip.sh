#!/bin/bash
# usage: dist/make_zip.sh <version>  -> PadHarbor-<version>.zip in the current folder
# dist/usb/padharbor/padharbor.sprx is the build that was tested on a console, not a fresh one.
set -e
V=${1:?version}; R=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
D="$T/PadHarbor-$V"; mkdir "$D"; cp -r "$R/dist/usb" "$D/usb"; cp "$R/INSTALL.md" "$R/LICENSE" "$D"
O="$PWD/PadHarbor-$V.zip"; rm -f "$O"; (cd "$T" && TZ=UTC zip -q -X -r "$O" "PadHarbor-$V"); sha256sum "$O"
