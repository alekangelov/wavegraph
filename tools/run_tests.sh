#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Runs every WaveGraph test scene headless at 44.1 and 48 kHz output, through
# the Godot bridge and the WaveGraph runtime (demo/addons/wavegraph/bin/).
# Usage: tools/run_tests.sh path/to/godot [test_name ...]   (fresh_import: the fresh-project import check)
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

# Engine errors left after the allow-list, from the output in $1.
unexpected_errors() {
	local errors
	errors=$(printf '%s\n' "$1" | grep -E 'SCRIPT ERROR|Parse Error|^ERROR:' || true)
	if [ -s "$PATTERNS" ] && [ -n "$errors" ]; then
		errors=$(printf '%s\n' "$errors" | grep -vEf "$PATTERNS" || true)
	fi
	printf '%s' "$errors"
}

# Fresh project (no .godot): the editor finds the addon during its first scan
# and loads the bridge mid-session, then --import quits. The import must
# register the extension without errors, and the next session (bridge loaded
# at startup) must shut down cleanly.
# Godot 4.8 and older can crash at exit of that first session whatever the
# extension does: the deferred _gen_extensions_docs call that loading an
# extension queues runs in Main::cleanup after EditorHelp freed its docs
# (fixed upstream by godotengine/godot d245eabd1c). Tolerated there only.
fresh_import_check() {
	local dir="$ROOT/build/fresh_import_project" out code version
	rm -rf "$dir"
	mkdir -p "$dir/addons"
	cp -r "$DEMO/addons/wavegraph" "$dir/addons/"
	rm -f "$dir/addons/wavegraph/bin/"~*
	printf 'config_version=5\n\n[application]\nconfig/name="fresh_import"\n' > "$dir/project.godot"
	version=$("$GODOT" --version 2>/dev/null | tr -d '\r')
	for pass in first second; do
		out=$(timeout 300 "$GODOT" --headless --path "$dir" --import 2>&1)
		code=$?
		out=$(printf '%s\n' "$out" | tr -d '\r')
		if [ $code -ne 0 ]; then
			if [ $pass = first ] && [[ "$version" =~ ^4\.[0-8]\. ]]; then
				echo "[fresh_import] first import exited with $code: known Godot $version exit crash (godotengine/godot d245eabd1c), tolerated"
			else
				failed=1; failures+=("[fresh_import] $pass import exited with $code")
				echo "[fresh_import] $pass import exited with $code"
			fi
		fi
		local errors
		errors=$(unexpected_errors "$out")
		if [ -n "$errors" ]; then
			failed=1; failures+=("[fresh_import] $pass import printed errors")
			echo "[fresh_import] $pass import FAILED: unexpected errors:"
			printf '%s\n' "$errors" | sort | uniq -c | sed 's/^/[fresh_import]   /'
		fi
		if [ $pass = first ] && ! grep -q 'res://addons/wavegraph/wavegraph.gdextension' "$dir/.godot/extension_list.cfg" 2>/dev/null; then
			failed=1; failures+=("[fresh_import] the first import didn't register the extension")
			echo "[fresh_import] FAILED: .godot/extension_list.cfg doesn't list the WaveGraph extension"
		fi
	done
	rm -rf "$dir"
	echo "[fresh_import] RESULT done"
}
if [ "$#" -eq 0 ] || [[ " ${TESTS[*]} " == *" fresh_import "* ]]; then
	fresh_import_check
fi
TESTS=($(printf '%s\n' "${TESTS[@]}" | grep -vx fresh_import || true))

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
