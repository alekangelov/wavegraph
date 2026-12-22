#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Packages the addon for release: dist/wavegraph-<version>.zip holding
# addons/wavegraph/ (scripts, the bridge library for every platform built, and
# the WaveGraph runtime next to each), plus LICENSE, NOTICE and README.md.
#
# Usage: tools/package_addon.sh <runtime-dir>
#   <runtime-dir> holds the runtime binaries to ship (any of
#   wavegraph_runtime.dll, libwavegraph_runtime.so (Linux),
#   libwavegraph_runtime.dylib, android/arm64-v8a/libwavegraph_runtime.so,
#   android/x86_64/libwavegraph_runtime.so). A runtime already in the addon's
#   bin/ (put there by the platform build scripts) is kept.
#   Web and iOS bridges link the runtime statically (scons ... runtime=static)
#   and need no runtime file; so does any bridge built that way.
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

# Every platform with a dynamically linked bridge build needs its runtime
# beside it (bin/<path>). A bridge linked with runtime=static carries the
# runtime inside: WG_STATIC_PLATFORMS="android linux ..." names those.
BIN="$OUT/addons/wavegraph/bin"
copy_runtime() { # <platform> <bridge glob> <runtime path under bin/ and the runtime dir>
	if ls "$BIN/"$2 >/dev/null 2>&1; then
		case " ${WG_STATIC_PLATFORMS:-} " in *" $1 "*) return ;; esac
		if [ -f "$BIN/$3" ]; then
			return
		fi
		if [ ! -f "$RUNTIME/$3" ]; then
			echo "missing $3 in $RUNTIME (the $1 bridge is built; set WG_STATIC_PLATFORMS=$1 if it links the runtime statically)" >&2
			exit 1
		fi
		mkdir -p "$(dirname "$BIN/$3")"
		cp "$RUNTIME/$3" "$BIN/$3"
	fi
}
copy_runtime windows "libwavegraph.windows.*.dll" wavegraph_runtime.dll
copy_runtime linux "libwavegraph.linux.*.so" libwavegraph_runtime.so
copy_runtime macos "libwavegraph.macos.*.framework" libwavegraph_runtime.dylib
copy_runtime android "libwavegraph.android.*.arm64.so" android/arm64-v8a/libwavegraph_runtime.so
copy_runtime android "libwavegraph.android.*.x86_64.so" android/x86_64/libwavegraph_runtime.so
# Web (*.wasm) and iOS (*.dylib) bridges always link the runtime statically.
rm -f "$BIN/"*.a

if ! ls "$OUT/addons/wavegraph/bin/"libwavegraph.* >/dev/null 2>&1; then
	echo "no bridge library in $ADDON/bin: build it with scons first" >&2
	exit 1
fi
cp "$ROOT/LICENSE" "$ROOT/NOTICE" "$ROOT/README.md" "$OUT/"
# A copy inside the addon, so it stays with the files people copy into a game.
cp "$ROOT/LICENSE" "$ROOT/NOTICE" "$OUT/addons/wavegraph/"
mkdir -p "$ROOT/dist"
ZIP="$ROOT/dist/wavegraph-$VERSION.zip"
rm -f "$ZIP"
(cd "$OUT" && if command -v zip >/dev/null; then zip -qr "$ZIP" .; elif [ -x /c/Windows/System32/tar.exe ]; then /c/Windows/System32/tar.exe -a -cf "$(cygpath -w "$ZIP")" *; else echo "install zip first" >&2; exit 1; fi)
rm -rf "$OUT"
echo "$ZIP"
