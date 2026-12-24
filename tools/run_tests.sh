#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Runs every WaveGraph test scene headless at 44.1 and 48 kHz output, through
# the Godot bridge and the WaveGraph runtime (demo/addons/wavegraph/bin/).
# Usage: tools/run_tests.sh path/to/godot [test_name ...]   (fresh_import: the fresh-project import check,
# mix_start: a project with mix settings starts without errors)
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
# A project with res://wavegraph_mix.tres: the settings apply while Godot starts,
# before it has an audio server. No errors, and the runtime plays at the
# project's mix rate once there is one.
mix_start_check() {
	local dir="$ROOT/build/mix_start_project" out errors pass
	rm -rf "$dir"
	mkdir -p "$dir/addons"
	cp -r "$DEMO/addons/wavegraph" "$dir/addons/"
	rm -f "$dir/addons/wavegraph/bin/"~*
	cp "$DEMO/examples/mixing/mix_settings.tres" "$dir/wavegraph_mix.tres"
	mkdir -p "$dir/examples/mixing"
	cp "$DEMO/examples/mixing/duck_music_under_dialogue.tres" "$dir/examples/mixing/"
	printf 'config_version=5\n\n[application]\nconfig/name="mix_start"\nrun/main_scene="res://main.tscn"\n\n[audio]\ndriver/mix_rate=32000\n' > "$dir/project.godot"
	printf '[gd_scene load_steps=2 format=3]\n\n[ext_resource type="Script" path="res://main.gd" id="1"]\n\n[node name="Main" type="Node"]\nscript = ExtResource("1")\n' > "$dir/main.tscn"
	cat > "$dir/main.gd" <<'EOF'
extends Node

func _ready() -> void:
	var graph := WaveGraph.new()
	var midi := PackedByteArray([0x4d, 0x54, 0x68, 0x64, 0, 0, 0, 6, 0, 0, 0, 1, 0, 96, 0x4d, 0x54, 0x72, 0x6b, 0, 0, 0, 12,
		0, 0x90, 60, 100, 96, 0x80, 60, 0, 0, 0xff, 0x2f, 0])
	var note := graph.add_node("midi_note", Vector2.ZERO)
	var osc := graph.add_node("oscillator", Vector2.ZERO)
	graph.connect_pins(note, "note_on", osc, "play")
	graph.connect_pins(osc, "audio", graph.add_node("output", Vector2.ZERO), "audio")
	graph.compile()
	var frames := WaveGraph.render_midi(midi, graph, {}, 0.5).size()
	var category := WaveGraphMixer.get_category("dialogue")
	var ok: bool = AudioServer.get_mix_rate() == 32000.0 and frames == 16000 and category.get("max_voices") == 1
	print("mix_start ", "PASS" if ok else "FAIL", ": rate %s, %d frames, %s" % [AudioServer.get_mix_rate(), frames, category])
	get_tree().quit(0 if ok else 1)
EOF
	"$GODOT" --headless --path "$dir" --import >/dev/null 2>&1
	for pass in editor game; do
		if [ $pass = editor ]; then
			out=$(timeout 300 "$GODOT" --headless --path "$dir" --editor --quit 2>&1 | tr -d '\r')
		else
			out=$(timeout 300 "$GODOT" --headless --path "$dir" --quit-after 600 2>&1 | tr -d '\r')
			if ! grep -q "mix_start PASS" <<< "$out"; then
				failed=1; failures+=("[mix_start] the settings or the mix rate didn't arrive")
				grep "mix_start" <<< "$out"
			fi
		fi
		errors=$(unexpected_errors "$out")
		if [ -n "$errors" ]; then
			failed=1; failures+=("[mix_start] starting the $pass printed errors")
			printf '%s\n' "$errors" | sort | uniq -c | sed 's/^/[mix_start]   /'
		fi
	done
	[ -n "${KEEP_PROJECT:-}" ] || rm -rf "$dir"
	echo "[mix_start] RESULT done"
}
if [ "$#" -eq 0 ] || [[ " ${TESTS[*]} " == *" mix_start "* ]]; then
	mix_start_check
fi
TESTS=($(printf '%s\n' "${TESTS[@]}" | grep -vx -e fresh_import -e mix_start || true))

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
