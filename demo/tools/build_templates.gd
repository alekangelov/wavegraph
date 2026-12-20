extends SceneTree
## Builds the starter graphs (the templates Studio offers) and saves them to
## tests/fixtures/templates/, where the tests use them. Every template is pure
## synthesis (no clips), so it works in any project.
## Run: godot --headless --path demo -s res://tools/build_templates.gd

const DIR := "res://tests/fixtures/templates"

var g: WaveGraph
var ids := {}
var failed := false


func _init() -> void:
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(DIR))
	for t in ["footsteps", "gun", "ui_kit", "engine", "ambience", "laser"]:
		g = WaveGraph.new()
		ids.clear()
		call("_build_" + t)
		var ok := g.compile()
		var path := "%s/%s.wavegraph" % [DIR, t]
		var err := ResourceSaver.save(g, path)
		print("%s: compiles %s %s, saved %s" % [t, ok, g.get_diagnostics(), err])
		failed = failed or not ok or err != OK
	quit(1 if failed else 0)


func n(key: String, type: String, x: float, y: float, props := {}) -> int:
	var id := g.add_node(type, Vector2(x, y))
	assert(id >= 0, "unknown node type %s" % type)
	for k in props:
		g.set_node_property(id, k, props[k])
	ids[key] = id
	return id


## Envelope (0-1) into a Gain (linear): through a Math node, which maps units.
func env_gain(env: String, vca: String) -> void:
	var pos: Vector2 = g.get_node(ids[vca]).position
	n(env + "_lin", "math", pos.x - 130, pos.y + 160, {"op": "multiply", "b": 1.0})
	w(env, "value", env + "_lin", "a")
	w(env + "_lin", "result", vca, "gain")


func w(from: String, from_pin: String, to: String, to_pin: String) -> void:
	var err := g.connect_pins(ids[from], from_pin, ids[to], to_pin)
	if err != "":
		failed = true
		push_error("%s.%s -> %s.%s: %s" % [from, from_pin, to, to_pin, err])


# Footsteps: a filtered noise burst per step. Hardness moves the band up and
# shortens the step; every play draws a new brightness and level.
func _build_footsteps() -> void:
	g.add_input("hardness", "float", "on_play")
	g.set_input_property("hardness", "default", 0.4)
	g.add_input("speed", "float", "continuous")
	g.set_input_property("speed", "default", 1.0)
	n("step", "on_play", 0, 0)
	n("hardness", "input", 0, 220, {"input": "hardness"})
	n("speed", "input", 0, 420, {"input": "speed"})
	n("bright", "random", 260, 120, {"min": 300.0, "max": 900.0})
	n("level", "random", 260, 320, {"min": 0.6, "max": 1.0})
	n("cutoff", "math", 520, 160, {"op": "multiply_add", "b": 2600.0})
	n("decay", "math", 520, 360, {"op": "multiply_add", "b": -60.0, "c": 110.0})
	n("env", "envelope_ad", 780, 300, {"attack": 1.5})
	n("noise", "noise", 780, 0, {"color": "pink", "level": 0.9})
	n("band", "filter", 1040, 0, {"mode": "bandpass", "resonance": 1.4})
	n("amp", "math", 1040, 300, {"op": "multiply"})
	n("vca", "gain", 1300, 60)
	n("speed_gain", "math", 1300, 360, {"op": "multiply_add", "b": 0.5, "c": 0.5})
	n("pace", "gain", 1560, 60)
	n("out", "output", 1820, 60)
	w("step", "fire", "noise", "start")
	w("step", "fire", "env", "trigger")
	w("step", "fire", "bright", "trigger")
	w("step", "fire", "level", "trigger")
	w("hardness", "value", "cutoff", "a")
	w("bright", "value", "cutoff", "c")
	w("hardness", "value", "decay", "a")
	w("decay", "result", "env", "decay")
	w("noise", "audio", "band", "audio")
	w("cutoff", "result", "band", "cutoff")
	w("env", "value", "amp", "a")
	w("level", "value", "amp", "b")
	w("band", "audio", "vca", "audio")
	w("amp", "result", "vca", "gain")
	w("env", "ended", "noise", "stop")
	w("speed", "value", "speed_gain", "a")
	w("vca", "audio", "pace", "audio")
	w("speed_gain", "result", "pace", "gain")
	w("pace", "audio", "out", "audio")


# Gun: start, loop and tail. Playing fires the first shot and keeps firing at
# "rate" shots per second; the "release" trigger stops the loop and plays the
# tail, after which the voice ends.
func _build_gun() -> void:
	g.add_input("rate", "float", "continuous")
	g.set_input_property("rate", "min", 1.0)
	g.set_input_property("rate", "max", 20.0)
	g.set_input_property("rate", "default", 10.0)
	g.add_input("release", "trigger")
	n("start", "on_play", 0, 0)
	n("rate", "input", 0, 220, {"input": "rate"})
	n("release", "input", 0, 640, {"input": "release"})
	n("interval", "math", 240, 220, {"op": "divide", "a": 1000.0})
	n("loop", "trigger_repeat", 480, 120)
	n("shot", "envelope_ad", 740, 0, {"attack": 0.5, "decay": 55.0})
	n("pitch", "random", 740, 220, {"min": 52.0, "max": 64.0})
	n("crack", "noise", 1000, -160, {"color": "white", "level": 1.0})
	n("thump", "oscillator", 1000, 60, {"wave": "sine", "level": 0.9})
	n("body", "mix", 1260, -60)
	n("vca", "gain", 1500, -60)
	n("tail_env", "envelope_ad", 740, 520, {"attack": 2.0, "decay": 650.0})
	n("tail_noise", "noise", 1000, 360, {"color": "brown", "level": 1.2})
	n("tail_tone", "filter", 1260, 360, {"mode": "lowpass", "cutoff": 700.0})
	n("tail_vca", "gain", 1500, 360)
	n("layers", "mix", 1740, 120)
	n("grit", "distortion", 1980, 120, {"drive": 14.0, "mix": 0.6})
	n("limit", "limiter", 2220, 120, {"ceiling": -1.0})
	n("out", "output", 2460, 120, {"hold": true})
	w("start", "fire", "loop", "start")
	w("start", "fire", "crack", "start")
	w("start", "fire", "thump", "play")
	w("start", "fire", "tail_noise", "start")
	w("rate", "value", "interval", "b")
	w("interval", "result", "loop", "interval")
	w("loop", "fire", "shot", "trigger")
	w("loop", "fire", "pitch", "trigger")
	w("pitch", "value", "thump", "frequency")
	w("crack", "audio", "body", "a")
	w("thump", "audio", "body", "b")
	w("body", "audio", "vca", "audio")
	env_gain("shot", "vca")
	w("release", "value", "loop", "stop")
	w("release", "value", "tail_env", "trigger")
	w("tail_noise", "audio", "tail_tone", "audio")
	w("tail_tone", "audio", "tail_vca", "audio")
	env_gain("tail_env", "tail_vca")
	w("tail_env", "ended", "out", "finish")
	w("vca", "audio", "layers", "a")
	w("tail_vca", "audio", "layers", "b")
	w("layers", "audio", "grit", "audio")
	w("grit", "audio", "limit", "audio")
	w("limit", "audio", "out", "audio")


# UI kit: click, hover, confirm and error, synthesized. "kind" picks the sound.
func _build_ui_kit() -> void:
	g.add_input("kind", "enum", "on_play")
	g.set_input_property("kind", "options", PackedStringArray(["Click", "Hover", "Confirm", "Error"]))
	n("play", "on_play", 0, 300)
	n("kind", "input", 0, 760, {"input": "kind"})
	var sounds := [
		["click", "sine", 2200.0, 14.0, 0.5],
		["hover", "triangle", 1100.0, 45.0, 0.25],
		["confirm", "triangle", 880.0, 220.0, 0.45],
		["error", "square", 170.0, 260.0, 0.3],
	]
	for i in sounds.size():
		var s: Array = sounds[i]
		var y := i * 200.0
		n(s[0] + "_env", "envelope_ad", 260, y, {"attack": 1.0, "decay": s[3]})
		n(s[0], "oscillator", 520, y, {"wave": s[1], "frequency": s[2], "level": s[4]})
		n(s[0] + "_vca", "gain", 780, y)
		w("play", "fire", s[0] + "_env", "trigger")
		w("play", "fire", s[0], "play")
		w(s[0] + "_env", "ended", s[0], "stop")
		w(s[0], "audio", s[0] + "_vca", "audio")
		env_gain(s[0] + "_env", s[0] + "_vca")
	# Confirm rises a fifth: a second tone 70 ms later.
	n("confirm_wait", "trigger_delay", 260, 860, {"time": 70.0})
	n("confirm2_env", "envelope_ad", 520, 860, {"attack": 1.0, "decay": 200.0})
	n("confirm2", "oscillator", 780, 860, {"wave": "triangle", "frequency": 1320.0, "level": 0.4})
	n("confirm2_vca", "gain", 1040, 860)
	n("confirm_mix", "mix", 1040, 400)
	w("play", "fire", "confirm_wait", "trigger")
	w("confirm_wait", "fire", "confirm2_env", "trigger")
	w("confirm_wait", "fire", "confirm2", "play")
	w("confirm2_env", "ended", "confirm2", "stop")
	w("confirm2", "audio", "confirm2_vca", "audio")
	env_gain("confirm2_env", "confirm2_vca")
	w("confirm_vca", "audio", "confirm_mix", "a")
	w("confirm2_vca", "audio", "confirm_mix", "b")
	n("error_tone", "filter", 1040, 600, {"mode": "lowpass", "cutoff": 1800.0})
	w("error_vca", "audio", "error_tone", "audio")
	n("pick", "state_blend", 1300, 300, {"time": 0.0})
	w("click_vca", "audio", "pick", "a")
	w("hover_vca", "audio", "pick", "b")
	w("confirm_mix", "audio", "pick", "c")
	w("error_tone", "audio", "pick", "d")
	w("kind", "value", "pick", "state")
	n("out", "output", 1560, 300)
	w("pick", "audio", "out", "audio")


# Engine: two synthesized loops follow RPM in pitch and crossfade from the
# low to the high one; "load" opens the filter and adds grit.
func _build_engine() -> void:
	g.add_input("rpm", "float", "continuous")
	g.set_input_property("rpm", "default", 0.2)
	g.set_input_property("rpm", "smoothing_ms", 150.0)
	g.add_input("load", "float", "continuous")
	g.set_input_property("load", "default", 0.5)
	n("start", "on_play", 0, 100)
	n("rpm", "input", 0, 400, {"input": "rpm"})
	n("load", "input", 0, 760, {"input": "load"})
	n("low_hz", "curve", 260, 300, {"points": [0.0, 32.0, 1.0, 110.0]})
	n("high_hz", "curve", 260, 500, {"points": [0.0, 70.0, 1.0, 240.0]})
	n("low", "oscillator", 520, 0, {"wave": "saw", "level": 0.6})
	n("high", "oscillator", 520, 260, {"wave": "square", "level": 0.35, "width": 0.3})
	n("blend", "curve", 520, 520, {"points": [0.0, 0.0, 0.35, 0.0, 0.8, 1.0, 1.0, 1.0]})
	n("mix", "crossfade", 780, 120)
	n("cutoff", "math", 780, 640, {"op": "multiply_add", "b": 3500.0, "c": 500.0})
	n("tone", "filter", 1040, 120, {"mode": "lowpass", "resonance": 1.2})
	n("grit", "distortion", 1300, 120, {"drive": 10.0})
	n("grit_mix", "math", 1040, 760, {"op": "multiply_add", "b": 0.6, "c": 0.1})
	n("level", "curve", 1300, 520, {"points": [0.0, 0.55, 1.0, 1.0]})
	n("gain", "gain", 1560, 120)
	n("limit", "limiter", 1820, 120, {"ceiling": -1.0})
	n("out", "output", 2080, 120)
	w("start", "fire", "low", "play")
	w("start", "fire", "high", "play")
	w("rpm", "value", "low_hz", "x")
	w("rpm", "value", "high_hz", "x")
	w("low_hz", "y", "low", "frequency")
	w("high_hz", "y", "high", "frequency")
	w("rpm", "value", "blend", "x")
	w("low", "audio", "mix", "a")
	w("high", "audio", "mix", "b")
	w("blend", "y", "mix", "mix")
	w("mix", "audio", "tone", "audio")
	w("load", "value", "cutoff", "a")
	w("cutoff", "result", "tone", "cutoff")
	w("tone", "audio", "grit", "audio")
	w("load", "value", "grit_mix", "a")
	w("grit_mix", "result", "grit", "mix")
	w("rpm", "value", "level", "x")
	w("grit", "audio", "gain", "audio")
	w("level", "y", "gain", "gain")
	w("gain", "audio", "limit", "audio")
	w("limit", "audio", "out", "audio")


# Ambience bed: pink noise through a slowly moving filter, with random chirps
# now and then, panned around and placed in a room.
func _build_ambience() -> void:
	g.add_input("density", "float", "continuous")
	g.set_input_property("density", "default", 0.35)
	n("start", "on_play", 0, 100)
	n("density", "input", 0, 560, {"input": "density"})
	n("bed", "noise", 260, 0, {"color": "pink", "level": 0.35})
	n("sweep", "lfo", 260, 200, {"rate": 0.08, "depth": 500.0, "offset": 900.0})
	n("wind", "filter", 520, 0, {"mode": "lowpass", "resonance": 2.0})
	n("every", "trigger_repeat", 260, 400, {"interval": 450.0})
	n("maybe", "chance", 520, 400)
	n("chirp_env", "envelope_ad", 780, 300, {"attack": 8.0, "decay": 120.0})
	n("chirp_hz", "random", 780, 500, {"min": 1800.0, "max": 3600.0})
	n("chirp_pan", "random", 780, 700, {"min": -0.8, "max": 0.8})
	n("chirp", "oscillator", 1040, 300, {"wave": "sine", "level": 0.2})
	n("chirp_vca", "gain", 1300, 300)
	n("chirp_place", "pan", 1560, 300)
	n("layers", "mix", 1820, 100)
	n("room", "reverb", 2080, 100, {"room": 0.8, "mix": 0.3})
	n("out", "output", 2340, 100)
	w("start", "fire", "bed", "start")
	w("start", "fire", "every", "start")
	w("start", "fire", "chirp", "play")
	w("bed", "audio", "wind", "audio")
	w("sweep", "value", "wind", "cutoff")
	w("every", "fire", "maybe", "trigger")
	w("density", "value", "maybe", "probability")
	w("maybe", "passed", "chirp_env", "trigger")
	w("maybe", "passed", "chirp_hz", "trigger")
	w("maybe", "passed", "chirp_pan", "trigger")
	w("chirp_hz", "value", "chirp", "frequency")
	w("chirp", "audio", "chirp_vca", "audio")
	env_gain("chirp_env", "chirp_vca")
	w("chirp_vca", "audio", "chirp_place", "audio")
	w("chirp_pan", "value", "chirp_place", "pan")
	w("wind", "audio", "layers", "a")
	w("chirp_place", "audio", "layers", "b")
	w("layers", "audio", "room", "audio")
	w("room", "audio", "out", "audio")


# Laser: a held voice; each "fire" trigger sweeps a saw down through a closing
# filter. "charge" raises pitch and brightness.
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
