#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Packages the addon for release: dist/wavegraph-<version>.zip holding
# addons/wavegraph/ (scripts, the bridge library for every platform built, and
# the WaveGraph runtime next to each), plus LICENSE, NOTICE and README.md.
#
# Usage: tools/package_addon.sh <runtime-dir>
#   <runtime-dir> holds the runtime binaries to ship (any of
#   wavegraph_runtime.dll, libwavegraph_runtime.so, libwavegraph_runtime.dylib).
# Build the bridge first (scons ... target=template_debug and template_release).
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
RUNTIME="${1:?usage: tools/package_addon.sh <runtime-dir>}"
ADDON="$ROOT/demo/addons/wavegraph"
VERSION=$(sed -n 's/^version="\(.*\)"/\1/p' "$ADDON/plugin.cfg")
OUT="$ROOT/dist/stage"
rm -rf "$OUT"
mkdir -p "$OUT/addons"
cp -r "$ADDON" "$OUT/addons/"
rm -f "$OUT/addons/wavegraph/bin/"*.exp "$OUT/addons/wavegraph/bin/"*.lib "$OUT/addons/wavegraph/bin/"*.pdb

# Every platform with a bridge build needs its runtime beside it.
copy_runtime() { # <bridge glob> <runtime file>
	if ls "$OUT/addons/wavegraph/bin/"$1 >/dev/null 2>&1; then
		if [ ! -f "$RUNTIME/$2" ]; then
			echo "missing $2 in $RUNTIME (the bridge for it is built)" >&2
			exit 1
		fi
		cp "$RUNTIME/$2" "$OUT/addons/wavegraph/bin/"
	fi
}
copy_runtime "libwavegraph.windows.*.dll" wavegraph_runtime.dll
copy_runtime "libwavegraph.linux.*.so" libwavegraph_runtime.so
copy_runtime "libwavegraph.macos.*.framework" libwavegraph_runtime.dylib

if ! ls "$OUT/addons/wavegraph/bin/"libwavegraph.* >/dev/null 2>&1; then
	echo "no bridge library in $ADDON/bin: build it with scons first" >&2
	exit 1
fi
cp "$ROOT/LICENSE" "$ROOT/NOTICE" "$ROOT/README.md" "$OUT/"
mkdir -p "$ROOT/dist"
ZIP="$ROOT/dist/wavegraph-$VERSION.zip"
rm -f "$ZIP"
(cd "$OUT" && if command -v zip >/dev/null; then zip -qr "$ZIP" .; else python -c "import shutil,sys; shutil.make_archive(sys.argv[1][:-4], 'zip', '.')" "$ZIP"; fi)
rm -rf "$OUT"
echo "$ZIP"
