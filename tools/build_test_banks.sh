#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Rebuilds the sound banks step43_banks loads (demo/tests/fixtures/banks/*.wgbank)
# from demo/tests/fixtures/banks/src with the runtime's bank builder, one bank
# per test mix rate. The tone clip streams (PCM16, 0.1 s resident head) so the
# test exercises the runtime's streaming I/O. The tone banks are kept at bank
# format 1 on purpose (step43 checks that old banks still load): rebuild them
# only when that check is dropped.
#
# step45_dlc_codecs loads the DLC banks: dlc/base (Vorbis and Opus clips, one
# streamed) as bank "base" version 1, dlc/patch as the patch "dlc" requiring
# base 1, and their manifest.
# Usage: tools/build_test_banks.sh path/to/wgtool [--dlc-only]
set -eu
WGTOOL="$1"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BANKS="$ROOT/demo/tests/fixtures/banks"
for rate in 44100 48000; do
	[ "${2:-}" = "--dlc-only" ] && break
	"$WGTOOL" bank build "$BANKS/src" --platform pc --rate "$rate" \
		--short pcm16 --stream-over 1 --stream-codec pcm16 --head 0.1 \
		-o "$BANKS/tone_$rate.wgbank"
done
for rate in 44100 48000; do
	"$WGTOOL" bank build "$BANKS/dlc/base" --platform pc --rate "$rate" --head 0.1 --short pcm16 \
		--name base --version 1 -o "$BANKS/dlc_base_$rate.wgbank"
	"$WGTOOL" bank build "$BANKS/dlc/patch" --platform pc --rate "$rate" --short pcm16 \
		--name dlc --version 1 --requires base:1 -o "$BANKS/dlc_patch_$rate.wgbank"
	"$WGTOOL" bank manifest "$BANKS/dlc_base_$rate.wgbank" "$BANKS/dlc_patch_$rate.wgbank" \
		-o "$BANKS/dlc_$rate.manifest.json"
done
