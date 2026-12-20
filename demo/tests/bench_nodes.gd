extends Node
## Per-node cost benchmark (not part of the test suite: the runner only picks
## up step*.tscn). Renders SECONDS of audio through each node with
## render_voice and prints microseconds of CPU per second of audio, best of
## RUNS. Run with a template_release build for stable numbers:
##   godot --headless --path demo res://tests/bench_nodes.tscn
## Each line is "BENCH <node> <us per second>"; "source:oscillator" is the
## oscillator alone (the floor every effect figure includes).

const SECONDS := 10.0
const RUNS := 5
const LOOP := "res://tests/fixtures/tone_loop_317hz.wav"
const TONE := "res://tests/fixtures/tone_gravel_300hz.wav"
const TABLE := "res://tests/fixtures/table_sine_square.wav"
var rate := 44100.0


func _ready() -> void:
	rate = AudioServer.get_mix_rate()
	var results := {}
	results["source:oscillator"] = _cost(_make([["on_play", {}], ["oscillator", {"frequency": 440.0, "level": 0.5}], ["output", {}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "audio"]]))
	results["source:oscillator saw"] = _cost(_make([["on_play", {}], ["oscillator", {"wave": "saw", "frequency": 440.0, "level": 0.5}], ["output", {}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "audio"]]))
	results["source:wavetable"] = _cost(_make([["on_play", {}], ["clip_sequence", {"clips": [TABLE]}], ["wavetable", {"frequency": 220.0, "position": 0.5, "level": 1.0}], ["output", {}]],
		[[0, "fire", 1, "next"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]]))
	results["source:loop_clip"] = _cost(_make([["on_play", {}], ["random_clip", {"sets": [{"clips": [LOOP]}]}], ["loop_clip", {}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]]))
	results["source:play_clip (loop)"] = _cost(_make([["on_play", {}], ["random_clip", {"sets": [{"clips": [LOOP]}]}], ["play_clip", {"mode": "loop"}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]]))
	results["source:noise brown"] = _cost(_make([["on_play", {}], ["noise", {"color": "brown"}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "audio", 2, "audio"]]))
	var effects := [
		["phaser", {}], ["chorus", {}], ["flanger", {}], ["pitch_shift", {"pitch": 7.0}],
		["reverb", {"room": 0.8, "mix": 0.5}], ["distortion", {"drive": 24.0}],
		["compressor", {"threshold": -20.0, "ratio": 10.0, "attack": 1.0, "release": 50.0}],
		["gate", {"threshold": -40.0}], ["limiter", {"ceiling": -1.0}],
		["eq", {"low_freq": 1000.0, "low_gain": 12.0}], ["filter", {"cutoff": 1000.0}],
		["delay", {"time": 250.0, "feedback": 0.5, "mix": 0.5}], ["tremolo", {}], ["ring_mod", {}],
		["bitcrusher", {}], ["width", {"width": 1.5}], ["pan", {"pan": 0.3}], ["gain", {"gain": 0.8}],
	]
	for e in effects:
		results[e[0]] = _cost(_make([["on_play", {}], ["oscillator", {"frequency": 440.0, "level": 0.5}], [e[0], e[1]], ["output", {}]],
			[[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, "audio", 3, "audio"]]))
	for k in results:
		print("BENCH %s %.0f" % [k, results[k]])
	print("BENCH done mix_rate %d seconds %.0f runs %d" % [rate, SECONDS, RUNS])
	get_tree().quit(0)


func _make(nodes: Array, wires: Array) -> WaveGraph:
	var g := WaveGraph.new()
	var ids := []
	for n in nodes:
		var id := g.add_node(n[0], Vector2(ids.size() * 200, 0))
		for k in n[1]:
			g.set_node_property(id, k, n[1][k])
		ids.append(id)
	for w in wires:
		var err := g.connect_pins(ids[w[0]], w[1], ids[w[2]], w[3])
		assert(err == "", "wire %s: %s" % [w, err])
	g.random_seed = 9
	if not g.compile():
		push_error("bench graph failed to compile: %s" % str(g.get_diagnostics()))
	return g


func _cost(g: WaveGraph) -> float:
	var best := INF
	for r in RUNS:
		var t0 := Time.get_ticks_usec()
		var out := g.render_voice({}, int(rate * SECONDS))
		var us := float(Time.get_ticks_usec() - t0) / (float(maxi(out.size(), 1)) / rate)
		best = minf(best, us)
	return best
