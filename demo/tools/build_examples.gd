extends SceneTree
## Builds the example graphs (weapon, engine, ambience, UI) and saves them as
## .wavegraph files. Run: godot --headless --path demo -s res://tools/build_examples.gd

var g: WaveGraph
var ids := {}


func _init() -> void:
	var only := OS.get_cmdline_user_args()
	for example in ["weapon", "engine", "ambience", "ui", "laser"]:
		if not only.is_empty() and not only.has(example):
			continue
		g = WaveGraph.new()
		ids.clear()
		call("_build_" + example)
		var ok := g.compile()
		var path := "res://examples/%s/%s.wavegraph" % [example, example]
		print("%s: compiles %s %s, saved %s" % [example, ok, g.get_diagnostics(), ResourceSaver.save(g, path)])
	quit()


func n(key: String, type: String, x: float, y: float, props := {}) -> int:
	var id := g.add_node(type, Vector2(x, y))
	for k in props:
		g.set_node_property(id, k, props[k])
	ids[key] = id
	return id


func w(from: String, from_pin: String, to: String, to_pin: String) -> void:
	var err := g.connect_pins(ids[from], from_pin, ids[to], to_pin)
	assert(err == "", "%s.%s -> %s.%s: %s" % [from, from_pin, to, to_pin, err])


func clips(folder: String, names: Array) -> Array:
	return names.map(func(f: String) -> String: return "res://examples/%s/sounds/%s" % [folder, f])


# Weapon: three layers with exact timing. The transient varies; distance
# softens the crack and dulls the whole shot.
func _build_weapon() -> void:
	g.add_input("distance", "float", "on_play")
	n("play", "on_play", 0, 200)
	n("pick_crack", "random_clip", 300, 0, {"sets": [{"clips": clips("weapon", ["shot_transient_1.wav", "shot_transient_2.wav", "shot_transient_3.wav"])}]})
	n("pitch", "random", 300, 220, {"min": -0.7, "max": 0.7})
	n("crack", "play_clip", 600, 0)
	n("body_wait", "trigger_delay", 300, 400, {"time": 12.0})
	n("pick_body", "random_clip", 600, 400, {"sets": [{"clips": clips("weapon", ["shot_body.wav"])}]})
	n("body", "play_clip", 900, 400)
	n("tail_wait", "trigger_delay", 300, 620, {"time": 40.0})
	n("pick_tail", "random_clip", 600, 620, {"sets": [{"clips": clips("weapon", ["shot_tail.wav"])}]})
	n("tail", "play_clip", 900, 620)
	n("distance", "input", 600, 860, {"input": "distance"})
	n("crack_level", "math", 900, 860, {"op": "multiply_add", "b": -0.7, "c": 1.0})
	n("tail_level", "math", 900, 1040, {"op": "multiply_add", "b": 0.8, "c": 0.6})
	n("layers", "mix", 1200, 300)
	n("dull", "curve", 1200, 860, {"points": [0.0, 12000.0, 1.0, 2500.0]})
	n("filter", "filter", 1500, 300)
	n("limit", "limiter", 1800, 300, {"ceiling": -1.0})
	n("out", "output", 2100, 300)
	w("play", "fire", "pick_crack", "pick")
	w("play", "fire", "pitch", "trigger")
	w("pick_crack", "picked", "crack", "play")
	w("pick_crack", "clip", "crack", "clip")
	w("pitch", "value", "crack", "pitch")
	w("play", "fire", "body_wait", "trigger")
	w("body_wait", "fire", "pick_body", "pick")
	w("pick_body", "picked", "body", "play")
	w("pick_body", "clip", "body", "clip")
	w("pitch", "value", "body", "pitch")
	w("play", "fire", "tail_wait", "trigger")
	w("tail_wait", "fire", "pick_tail", "pick")
	w("pick_tail", "picked", "tail", "play")
	w("pick_tail", "clip", "tail", "clip")
	w("crack", "audio", "layers", "a")
	w("body", "audio", "layers", "b")
	w("tail", "audio", "layers", "c")
	w("distance", "value", "crack_level", "a")
	w("crack_level", "result", "layers", "gain_a")
	w("distance", "value", "tail_level", "a")
	w("tail_level", "result", "layers", "gain_c")
	w("distance", "value", "dull", "x")
	w("dull", "y", "filter", "cutoff")
	w("layers", "audio", "filter", "audio")
	w("filter", "audio", "limit", "audio")
	w("limit", "audio", "out", "audio")


# Engine: two loops follow RPM in pitch and crossfade from low to high.
func _build_engine() -> void:
	g.add_input("rpm", "float", "continuous")
	g.set_input_property("rpm", "default", 0.2)
	g.set_input_property("rpm", "smoothing_ms", 150.0)
	n("start", "on_play", 0, 100)
	n("pick_low", "random_clip", 300, 0, {"sets": [{"clips": clips("engine", ["engine_low.wav"])}]})
	n("pick_high", "random_clip", 300, 300, {"sets": [{"clips": clips("engine", ["engine_high.wav"])}]})
	n("rpm", "input", 0, 560, {"input": "rpm"})
	n("low_pitch", "curve", 300, 560, {"points": [0.0, -4.0, 1.0, 14.0]})
	n("high_pitch", "curve", 300, 760, {"points": [0.0, -14.0, 1.0, 4.0]})
	n("low", "loop_clip", 600, 0, {"crossfade": 60.0})
	n("high", "loop_clip", 600, 300, {"crossfade": 60.0})
	n("blend", "curve", 600, 760, {"points": [0.0, 0.0, 0.35, 0.0, 0.8, 1.0, 1.0, 1.0]})
	n("mix", "crossfade", 900, 150)
	n("level", "curve", 900, 560, {"points": [0.0, 0.55, 1.0, 1.0]})
	n("gain", "gain", 1200, 150)
	n("limit", "limiter", 1500, 150, {"ceiling": -1.0})
	n("out", "output", 1800, 150)
	w("start", "fire", "pick_low", "pick")
	w("start", "fire", "pick_high", "pick")
	w("pick_low", "picked", "low", "play")
	w("pick_low", "clip", "low", "clip")
	w("pick_high", "picked", "high", "play")
	w("pick_high", "clip", "high", "clip")
	w("rpm", "value", "low_pitch", "x")
	w("rpm", "value", "high_pitch", "x")
	w("low_pitch", "y", "low", "pitch")
	w("high_pitch", "y", "high", "pitch")
	w("low", "audio", "mix", "a")
	w("high", "audio", "mix", "b")
	w("rpm", "value", "blend", "x")
	w("blend", "y", "mix", "mix")
	w("rpm", "value", "level", "x")
	w("mix", "audio", "gain", "audio")
	w("level", "y", "gain", "gain")
	w("gain", "audio", "limit", "audio")
	w("limit", "audio", "out", "audio")


# Ambience: two environment loops; changing "place" crossfades over 2 s. The
# cave gets a reverb.
func _build_ambience() -> void:
	g.add_input("place", "enum", "continuous")
	g.set_input_property("place", "options", PackedStringArray(["Forest", "Cave"]))
	n("start", "on_play", 0, 150)
	n("pick_forest", "random_clip", 300, 0, {"sets": [{"clips": clips("ambience", ["forest_loop.wav"])}]})
	n("pick_cave", "random_clip", 300, 320, {"sets": [{"clips": clips("ambience", ["cave_loop.wav"])}]})
	n("forest", "loop_clip", 600, 0, {"crossfade": 400.0})
	n("cave", "loop_clip", 600, 320, {"crossfade": 400.0})
	n("echo", "reverb", 900, 320, {"room": 0.85, "mix": 0.35})
	n("place", "input", 600, 620, {"input": "place"})
	n("blend", "state_blend", 1200, 150, {"time": 2000.0})
	n("limit", "limiter", 1500, 150, {"ceiling": -2.0})
	n("out", "output", 1800, 150)
	w("start", "fire", "pick_forest", "pick")
	w("start", "fire", "pick_cave", "pick")
	w("pick_forest", "picked", "forest", "play")
	w("pick_forest", "clip", "forest", "clip")
	w("pick_cave", "picked", "cave", "play")
	w("pick_cave", "clip", "cave", "clip")
	w("cave", "audio", "echo", "audio")
	w("forest", "audio", "blend", "a")
	w("echo", "audio", "blend", "b")
	w("place", "value", "blend", "state")
	w("blend", "audio", "limit", "audio")
	w("limit", "audio", "out", "audio")


# UI: a blip with a little pitch variation; a shared cooldown swallows
# accidental double clicks.
func _build_ui() -> void:
	n("click", "on_play", 0, 100)
	n("debounce", "cooldown", 300, 100, {"time": 80.0, "scope": "graph"})
	n("pick", "random_clip", 600, 0, {"sets": [{"clips": clips("ui", ["ui_blip.wav"])}]})
	n("pitch", "random", 600, 240, {"min": -2.0, "max": 2.0})
	n("blip", "play_clip", 900, 100)
	n("out", "output", 1200, 100)
	w("click", "fire", "debounce", "trigger")
	w("debounce", "passed", "pick", "pick")
	w("debounce", "passed", "pitch", "trigger")
	w("pick", "picked", "blip", "play")
	w("pick", "clip", "blip", "clip")
	w("pitch", "value", "blip", "pitch")
	w("blip", "audio", "out", "audio")


# Laser: pure synthesis, no clips. One held voice waits for "fire" triggers
# from game code: each shot is a saw that sweeps down, through a filter that
# closes with it, thickened by chorus with a short echo. "charge" raises the
# pitch and brightness of the next shots.
func _build_laser() -> void:
	g.add_input("fire", "trigger")
	g.add_input("charge", "float", "continuous")
	g.set_input_property("charge", "default", 0.3)
	n("fire", "input", 0, 40, {"input": "fire"})
	n("charge", "input", 0, 460, {"input": "charge"})
	n("start", "on_play", 440, -120)
	n("sweep", "envelope_ad", 220, 0, {"attack": 1.0, "decay": 260.0})
	n("amp", "adsr", 220, 200, {"attack": 2.0, "decay": 240.0, "sustain": 0.0, "release": 40.0})
	n("top", "math", 220, 440, {"op": "multiply_add", "b": 1800.0, "c": 900.0})
	n("pitch", "math", 440, 0, {"op": "multiply_add", "c": 140.0})
	n("bright", "math", 440, 200, {"op": "multiply_add", "b": 5200.0, "c": 400.0})
	n("osc", "oscillator", 660, 0, {"wave": "saw", "level": 0.35})
	n("sub", "oscillator", 660, 280, {"wave": "square", "level": 0.12})
	n("mix", "mix", 880, 100)
	n("tone", "filter", 1100, 100, {"mode": "lowpass", "resonance": 4.0})
	n("vca", "gain", 1320, 160)
	n("chorus", "chorus", 1540, 160, {"rate": 0.6, "depth": 3.0, "mix": 0.4})
	n("echo", "delay", 1760, 160, {"time": 140.0, "mix": 0.25, "feedback": 0.3})
	n("out", "output", 1980, 160, {"hold": true})
	w("start", "fire", "osc", "play")
	w("start", "fire", "sub", "play")
	w("fire", "value", "sweep", "trigger")
	w("fire", "value", "amp", "gate")
	w("charge", "value", "top", "a")
	w("sweep", "value", "pitch", "a")
	w("top", "result", "pitch", "b")
	w("sweep", "value", "bright", "a")
	w("pitch", "result", "osc", "frequency")
	w("pitch", "result", "sub", "frequency")
	w("osc", "audio", "mix", "a")
	w("sub", "audio", "mix", "b")
	w("mix", "audio", "tone", "audio")
	w("bright", "result", "tone", "cutoff")
	w("tone", "audio", "vca", "audio")
	w("amp", "value", "vca", "gain")
	w("vca", "audio", "chorus", "audio")
	w("chorus", "audio", "echo", "audio")
	w("echo", "audio", "out", "audio")
