#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Rebuilds the sound banks step43_banks loads (demo/tests/fixtures/banks/*.wgbank)
# from demo/tests/fixtures/banks/src with the runtime's bank builder, one bank
# per test mix rate. The tone clip streams (PCM16, 0.1 s resident head) so the
# test exercises the runtime's streaming I/O. Run it when the bank format changes.
# Usage: tools/build_test_banks.sh path/to/wgtool
set -eu
WGTOOL="$1"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BANKS="$ROOT/demo/tests/fixtures/banks"
for rate in 44100 48000; do
	"$WGTOOL" bank build "$BANKS/src" --platform pc --rate "$rate" \
		--short pcm16 --stream-over 1 --stream-codec pcm16 --head 0.1 \
		-o "$BANKS/tone_$rate.wgbank"
done
