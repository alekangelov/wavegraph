#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Runs every WaveGraph test scene headless at 44.1 and 48 kHz output, through
# the Godot bridge and the WaveGraph runtime (demo/addons/wavegraph/bin/).
# Usage: tools/run_tests.sh path/to/godot [test_name ...]
#
# A test fails when Godot exits non-zero, or when its output contains a
# GDScript error (SCRIPT ERROR, Parse Error) or an engine ERROR: line that
# isn't on the allow-list in tools/test_error_allowlist.txt. A runtime error
# inside a test helper stops that helper silently, so without this check the
# test could still report PASS.
#
# Set WAVEGRAPH_CI=1 on shared CI runners: timing budgets in the tests widen
# (see WGTest.time_budget()); they stay strict locally.
set -u
GODOT="$1"; shift
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEMO="$ROOT/demo"
ALLOWLIST="$ROOT/tools/test_error_allowlist.txt"
TESTS=("$@")
if [ ${#TESTS[@]} -eq 0 ]; then
	TESTS=($(cd "$DEMO/tests" && ls step*.tscn | sed 's/\.tscn$//' | sort -V))
fi

# Allow-list patterns without comments and blank lines.
PATTERNS=$(mktemp)
trap 'rm -f "$PATTERNS"' EXIT
grep -vE '^[[:space:]]*(#|$)' "$ALLOWLIST" > "$PATTERNS" 2>/dev/null || true

failed=0
failures=()
"$GODOT" --headless --path "$DEMO" --import >/dev/null 2>&1

for rate in 44100 48000; do
	printf '[audio]\ndriver/mix_rate=%s\n' "$rate" > "$DEMO/override.cfg"
	for t in "${TESTS[@]}"; do
		out=$(timeout 300 "$GODOT" --headless --path "$DEMO" "res://tests/$t.tscn" 2>&1)
		code=$?
		out=$(printf '%s\n' "$out" | tr -d '\r')
		echo "$out" | grep -E 'RESULT|BASELINE|FAILED|SCRIPT ERROR|Parse Error|ERROR:' | sed "s/^/[$rate] /"
		if [ $code -ne 0 ]; then
			failed=1; failures+=("[$rate] $t exited with $code")
			echo "[$rate] $t exited with $code"
		fi
		# GDScript errors always fail; engine errors fail unless allow-listed.
		script_errors=$(echo "$out" | grep -E 'SCRIPT ERROR|Parse Error' || true)
		engine_errors=$(echo "$out" | grep -E '^ERROR:' | grep -vE 'SCRIPT ERROR|Parse Error' || true)
		if [ -s "$PATTERNS" ] && [ -n "$engine_errors" ]; then
			engine_errors=$(echo "$engine_errors" | grep -vEf "$PATTERNS" || true)
		fi
		if [ -n "$script_errors$engine_errors" ]; then
			failed=1; failures+=("[$rate] $t printed errors")
			echo "[$rate] $t FAILED: unexpected errors in output (see tools/test_error_allowlist.txt):"
			printf '%s\n%s\n' "$script_errors" "$engine_errors" | grep -v '^$' | sort | uniq -c | sed "s/^/[$rate]   /"
		fi
	done
done
rm -f "$DEMO/override.cfg"
if [ $failed -eq 0 ]; then
	echo "ALL TESTS PASSED"
else
	printf '%s\n' "${failures[@]}"
	echo "SOME TESTS FAILED"
fi
exit $failed
