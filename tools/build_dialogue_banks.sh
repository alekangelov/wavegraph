#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Rebuilds the per-language dialogue banks the dialogue test loads
# (demo/tests/fixtures/dialogue/banks/dialogue-<lang>-<rate>.wgbank) from
# demo/tests/fixtures/dialogue/dialogue.wgdialogue with the runtime's bank
# builder: one bank per language with takes, per test mix rate. Takes stream
# over 1 s (PCM16), so the test also exercises streamed dialogue.
# Usage: tools/build_dialogue_banks.sh path/to/wgtool
set -eu
WGTOOL="$1"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEMO="$ROOT/demo"
TABLE="$DEMO/tests/fixtures/dialogue/dialogue.wgdialogue"
OUT="$DEMO/tests/fixtures/dialogue/banks"
mkdir -p "$OUT"
for lang in fr de; do
	for rate in 44100 48000; do
		"$WGTOOL" bank build "$DEMO" --language "$lang" --dialogue "$TABLE" --platform pc --rate "$rate" \
			--short pcm16 --stream-over 1 --stream-codec pcm16 --head 0.2 \
			-o "$OUT/dialogue-$lang-$rate.wgbank"
	done
done
