#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# End to end: a game whose graph and music reference samples outside the
# project (by absolute path, as WaveGraph Studio's Samples panel does while
# you work) exports with those samples packed in, and still plays them after
# the outside folder is gone. Needs Godot's export templates for this version.
#
# Usage: tools/export_external_samples_check.sh path/to/godot [--keep]
#
# Checks:
#   - the export succeeds and the plugin reports the packed samples;
#   - the project's own files are unchanged (still the absolute paths);
#   - with the outside library moved away, the exported game plays the
#     graph's and the music's samples (non-silent renders), from the pack.
set -u
GODOT="$1"; shift
KEEP="${1:-}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
PROJ="$TMP/proj"
LIB="$TMP/Outside Library"
OUT="$TMP/out"
fail=0
check() { # name ok detail
	if [ "$2" = 1 ]; then echo "PASS $1"; else echo "FAIL $1  -- $3"; fail=1; fi
}
cleanup() { [ "$KEEP" = "--keep" ] && echo "kept $TMP" || rm -rf "$TMP"; }
trap cleanup EXIT

mkdir -p "$PROJ/addons" "$LIB/Pads" "$OUT"
cp -r "$ROOT/demo/addons/wavegraph" "$PROJ/addons/"
# Absolute paths the way Godot writes them (forward slashes; C:/... on Windows).
if command -v cygpath > /dev/null; then LIB_G="$(cygpath -m "$LIB")"; else LIB_G="$LIB"; fi

python3 - "$LIB" << 'EOF' || python - "$LIB" << 'EOF2'
import math, struct, sys, wave, os
lib = sys.argv[1]
def w(path, hz, sec):
    with wave.open(path, "wb") as f:
        f.setnchannels(1); f.setsampwidth(2); f.setframerate(44100)
        f.writeframes(b"".join(struct.pack("<h", int(math.sin(2*math.pi*hz*i/44100)*16000)) for i in range(int(sec*44100))))
w(os.path.join(lib, "kick 01.wav"), 90, 0.4)
w(os.path.join(lib, "Pads", "pad.wav"), 220, 2.0)
EOF
import math, struct, sys, wave, os
lib = sys.argv[1]
def w(path, hz, sec):
    with wave.open(path, "wb") as f:
        f.setnchannels(1); f.setsampwidth(2); f.setframerate(44100)
        f.writeframes(b"".join(struct.pack("<h", int(math.sin(2*math.pi*hz*i/44100)*16000)) for i in range(int(sec*44100))))
w(os.path.join(lib, "kick 01.wav"), 90, 0.4)
w(os.path.join(lib, "Pads", "pad.wav"), 220, 2.0)
EOF2

cat > "$PROJ/project.godot" << 'EOF'
config_version=5

[application]

config/name="external_samples"
run/main_scene="res://main.tscn"

[editor_plugins]

enabled=PackedStringArray("res://addons/wavegraph/plugin.cfg")
EOF

cat > "$PROJ/make.gd" << EOF
extends SceneTree
func _init() -> void:
	var g := WaveGraph.new()
	var on_play := g.add_node("on_play", Vector2.ZERO)
	var pick := g.add_node("random_clip", Vector2(200, 0))
	var play := g.add_node("play_clip", Vector2(400, 0))
	var out := g.add_node("output", Vector2(600, 0))
	g.set_node_property(pick, "sets", [{"clips": ["$LIB_G/kick 01.wav"], "weights": [1.0]}])
	for c in [[on_play, "fire", pick, "pick"], [pick, "clip", play, "clip"], [pick, "picked", play, "play"], [play, "audio", out, "audio"], [play, "ended", out, "finish"]]:
		var err: String = g.connect_pins(c[0], c[1], c[2], c[3])
		assert(err == "", err)
	var f := FileAccess.open("res://sfx.wavegraph", FileAccess.WRITE)
	f.store_string(g.to_text())
	f.close()
	var m := WaveGraphMusic.new()
	m.add_segment("a", 1)
	m.add_stem("a", "pad", "$LIB_G/Pads/pad.wav")
	m.add_state("s")
	m.add_to_playlist("s", "a")
	f = FileAccess.open("res://music.wavemusic", FileAccess.WRITE)
	f.store_string(m.to_text())
	f.close()
	quit()
EOF

cat > "$PROJ/main.gd" << 'EOF'
extends Node
func _peak(frames: PackedVector2Array) -> float:
	var p := 0.0
	for v in frames:
		p = maxf(p, maxf(absf(v.x), absf(v.y)))
	return p
func _ready() -> void:
	var rate := AudioServer.get_mix_rate()
	var g: WaveGraph = load("res://sfx.wavegraph")
	var m: WaveGraphMusic = load("res://music.wavemusic")
	var gp := _peak(g.render_voice({}, int(rate))) if g else -1.0
	var mp := _peak(m.render_music(int(rate))) if m else -1.0
	print("EXT_GRAPH_PEAK=%.4f" % gp)
	print("EXT_MUSIC_PEAK=%.4f" % mp)
	print("EXT_CLIPS=%s" % str(g.get_clip_paths() if g else []))
	get_tree().quit(0 if gp > 0.05 and mp > 0.05 else 1)
EOF
printf '[gd_scene format=3]\n\n[ext_resource type="Script" path="res://main.gd" id="1"]\n\n[node name="main" type="Node"]\nscript = ExtResource("1")\n' > "$PROJ/main.tscn"
sed -e 's#^export_path=.*#export_path="'"$OUT"'/game.exe"#' -e '/^\[preset.1\]/,$d' "$ROOT/demo/export_presets.cfg" > "$PROJ/export_presets.cfg"

# The first import of a fresh project can crash at exit in some Godot 4.8
# builds after finishing (godotengine/godot d245eabd1c; see run_tests.sh).
( timeout 300 "$GODOT" --headless --path "$PROJ" --import > "$TMP/import.log" 2>&1 ) 2> /dev/null || true
timeout 120 "$GODOT" --headless --path "$PROJ" -s res://make.gd > "$TMP/make.log" 2>&1
check "the project references both samples by absolute path" "$(grep -q "Outside Library/kick 01.wav" "$PROJ/sfx.wavegraph" && grep -q "Outside Library/Pads/pad.wav" "$PROJ/music.wavemusic" && echo 1)" "$(tail -5 "$TMP/make.log")"
cp "$PROJ/sfx.wavegraph" "$TMP/sfx.before"
cp "$PROJ/music.wavemusic" "$TMP/music.before"

timeout 600 "$GODOT" --headless --path "$PROJ" --export-debug "Windows Desktop" "$OUT/game.exe" > "$TMP/export.log" 2>&1
check "export succeeds" "$([ -f "$OUT/game.pck" ] && echo 1)" "$(tail -15 "$TMP/export.log")"
check "the export packs the 2 outside samples" "$(grep -q "WaveGraph: packed 2 samples from outside the project" "$TMP/export.log" && echo 1)" "$(grep -i wavegraph "$TMP/export.log" | tail -5)"
check "the project's files are unchanged" "$(cmp -s "$PROJ/sfx.wavegraph" "$TMP/sfx.before" && cmp -s "$PROJ/music.wavemusic" "$TMP/music.before" && echo 1)" "a document changed"

mv "$LIB" "$TMP/moved away"
GAME="$OUT/game.console.exe"; [ -f "$GAME" ] || GAME="$OUT/game.exe"
timeout 120 "$GAME" --headless > "$TMP/run.log" 2>&1
code=$?
check "the exported game plays the graph's outside sample from the pack" "$(grep -qE 'EXT_GRAPH_PEAK=0\.(0[5-9]|[1-9])' "$TMP/run.log" && echo 1)" "$(grep -E 'EXT_|ERROR' "$TMP/run.log" | head -5)"
check "the exported game plays the music's outside sample from the pack" "$(grep -qE 'EXT_MUSIC_PEAK=0\.(0[5-9]|[1-9])' "$TMP/run.log" && echo 1)" "$(grep -E 'EXT_|ERROR' "$TMP/run.log" | head -5)"
check "the exported graph names the packed copy" "$(grep -q 'EXT_CLIPS=.*res://wavegraph_samples/' "$TMP/run.log" && echo 1)" "$(grep EXT_CLIPS "$TMP/run.log")"
check "the game exits cleanly" "$([ $code = 0 ] && echo 1)" "exit $code"

[ $fail = 0 ] && echo "ALL PASSED" || echo "SOME CHECKS FAILED"
exit $fail
