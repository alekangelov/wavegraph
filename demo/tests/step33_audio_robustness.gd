extends WGTest
## 2.0.1: robustness of the real-time audio path. NaN and infinite controls
## never crash or reach the output; Stop ends a virtual synth voice; graph-
## scope Cooldown counts audio frames (exact and repeatable offline); Trigger
## Repeat doesn't drift; offline renders never share random state with a
## playing voice; effects give the same samples at every block size; virtual
## voices switch with hysteresis; a voice that ends zero-fills the buffer.

const CLICK := "res://tests/fixtures/click_2ms.wav"
const TONE_A := "res://tests/fixtures/tone_gravel_300hz.wav"
const TONE_B := "res://tests/fixtures/tone_concrete_500hz.wav"
const TABLE := "res://tests/fixtures/table_sine_square.wav"
var rate := 44100.0
var lead := 0


func _ready() -> void:
	test_name = "STEP33"
	rate = AudioServer.get_mix_rate()
	var plain := _make([["on_play", {}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	lead = _onsets(plain.render_voice({}, 4000))[0]
	_non_finite_controls()
	_virtual_synth_stop()
	_graph_cooldown_offline()
	_trigger_repeat_no_drift()
	_offline_random_is_private()
	_block_size_identity()
	_virtual_hysteresis()
	_end_zero_fill()
	finish()


## Builds a graph from [type, {properties}] entries and [from, pin, to, pin]
## wires (indices into the node list).
func _make(nodes: Array, wires: Array, inputs := []) -> WaveGraph:
	var g := WaveGraph.new()
	for input in inputs:
		g.add_input(input[0], input[1], input[2])
	var ids := []
	for n in nodes:
		var id := g.add_node(n[0], Vector2(ids.size() * 260, 0))
		for k in n[1]:
			g.set_node_property(id, k, n[1][k])
		ids.append(id)
	for w in wires:
		var err := g.connect_pins(ids[w[0]], w[1], ids[w[2]], w[3])
		assert(err == "", "wire %s: %s" % [w, err])
	g.random_seed = 7
	var ok := g.compile()
	if not ok:
		check("graph compiles", false, str(g.get_diagnostics()))
	return g


func _onsets(frames: PackedVector2Array) -> Array:
	var out := []
	var quiet := 1000
	for i in frames.size():
		if absf(frames[i].x) > 0.05:
			if quiet >= 200:
				out.append(i)
			quiet = 0
		else:
			quiet += 1
	return out


func _click_set() -> Dictionary:
	return {"sets": [{"clips": [CLICK]}]}


func _all_finite(frames: PackedVector2Array) -> bool:
	for f in frames:
		if not (is_finite(f.x) and is_finite(f.y)):
			return false
	return true


static func _mix(pb: AudioStreamPlayback, frames: int) -> PackedVector2Array:
	var out := PackedVector2Array()
	while out.size() < frames:
		var chunk := pb.mix_audio(1.0, mini(512, frames - out.size()))
		out.append_array(chunk)
		if chunk.size() == 0 or not pb.is_playing():
			break
	return out


## A saw through one effect node (index 2) into the Output; extra nodes after.
func _through(effect: String, props: Dictionary, extra_nodes := [], extra_wires := [], inputs := []) -> WaveGraph:
	var nodes := [["on_play", {}], ["oscillator", {"wave": "saw", "frequency": 220.0, "level": 0.5}], [effect, props], ["output", {}]]
	nodes.append_array(extra_nodes)
	var wires := [[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, "audio", 3, "audio"]]
	wires.append_array(extra_wires)
	return _make(nodes, wires, inputs)


# 1. NaN / infinity: a Math divide by a tiny number gives infinity, times 0
# gives NaN; both, and NaN / infinite parameters from game code, feed the
# delay-line and filter controls. No crash, and the output stays finite.
func _non_finite_controls() -> void:
	var math := [["math", {"op": "divide", "a": 1e30, "b": 1e-30}], ["math", {"op": "multiply", "b": 0.0}]]
	var math_wires := [[4, "result", 5, "a"]]
	var cases := [["chorus", "depth"], ["chorus", "rate"], ["flanger", "rate"], ["pitch_shift", "pitch"], ["doppler", "speed"], ["filter", "cutoff"], ["phaser", "rate"], ["eq", "low_freq"], ["compressor", "threshold"], ["reverb", "room"], ["delay", "time"]]
	for c in cases:
		for from in [[4, "result"], [5, "result"]]: # infinity, NaN
			var wires := math_wires.duplicate()
			wires.append([from[0], from[1], 2, c[1]])
			var g := _through(c[0], {}, math, wires)
			var out := g.render_voice({}, int(rate * 0.3))
			check("%s %s from %s renders finite audio" % [c[0], c[1], "infinity" if from[0] == 4 else "NaN"], out.size() == int(rate * 0.3) and _all_finite(out))
		# The same control as a graph input set to NaN / infinity by game code.
		var gi := _through(c[0], {}, [["input", {"input": "x"}]], [[4, "value", 2, c[1]]], [["x", "float", "continuous"]])
		var bad := gi.render_voice({"x": NAN}, int(rate * 0.2), [{"frame": int(rate * 0.1), "input": "x", "value": INF}])
		check("%s %s from a NaN / infinite parameter renders finite audio" % [c[0], c[1]], bad.size() == int(rate * 0.2) and _all_finite(bad))
	# A NaN parameter falls back to the input's default.
	var g2 := _through("gain", {}, [["input", {"input": "x"}]], [[4, "value", 2, "gain"]], [["x", "float", "continuous"]])
	g2.set_input_property("x", "default", 0.25)
	g2.compile()
	var ref := g2.render_voice({}, 4096)
	var nan_in := g2.render_voice({"x": NAN}, 4096)
	check("a NaN parameter plays as the input's default", nan_in == ref and WGTest.peak(ref) > 0.05)


# 3. Stop while virtual still ends Oscillator and Wavetable voices.
func _virtual_synth_stop() -> void:
	for synth in ["oscillator", "wavetable"]:
		var g: WaveGraph
		if synth == "wavetable":
			g = _make([["on_play", {}], ["input", {"input": "stop"}], [synth, {"frequency": 220.0}], ["output", {}], ["random_clip", {"sets": [{"clips": [TABLE]}]}]],
				[[0, "fire", 4, "pick"], [4, "clip", 2, "clip"], [4, "picked", 2, "play"], [1, "value", 2, "stop"], [2, "audio", 3, "audio"]], [["stop", "trigger", "continuous"]])
		else:
			g = _make([["on_play", {}], ["input", {"input": "stop"}], [synth, {"frequency": 220.0}], ["output", {}]],
				[[0, "fire", 2, "play"], [1, "value", 2, "stop"], [2, "audio", 3, "audio"]], [["stop", "trigger", "continuous"]])
		g.virtualize = true
		var pb: AudioStreamPlayback = g.instantiate_playback()
		pb.start(0.0)
		_mix(pb, 4096)
		pb.set_audibility(0.0)
		_mix(pb, 4096)
		check("%s voice went virtual" % synth, pb.is_virtual())
		pb.fire("stop")
		_mix(pb, int(rate * 0.2))
		check("Stop while virtual ends the %s voice" % synth, not pb.is_playing())
		pb.stop()


# 6. Graph-scope Cooldown counts audio frames: offline renders are exact and
# repeatable, and a seed -1 render continues where the last one ended.
func _graph_cooldown_offline() -> void:
	var g := _make([["on_play", {}], ["trigger_repeat", {"interval": 100.0, "count": 10.0}], ["cooldown", {"time": 50.0, "scope": "graph"}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "fire", 2, "trigger"], [2, "passed", 3, "pick"], [3, "picked", 4, "play"], [3, "clip", 4, "clip"], [4, "audio", 5, "audio"]])
	var counts := []
	for seed in [-1, -1, 3, 3]:
		counts.append(_onsets(g.render_voice({}, int(rate * 1.2), [], seed)).size())
	check("graph-scope Cooldown passes every 100 ms repeat offline (deterministic)", counts == [10, 10, 10, 10], str(counts))
	var g2 := _make([["on_play", {}], ["trigger_repeat", {"interval": 100.0, "count": 10.0}], ["cooldown", {"time": 150.0, "scope": "graph"}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "fire", 2, "trigger"], [2, "passed", 3, "pick"], [3, "picked", 4, "play"], [3, "clip", 4, "clip"], [4, "audio", 5, "audio"]])
	var on := _onsets(g2.render_voice({}, int(rate * 1.2), [], 1)).map(func(f: int) -> int: return f - lead)
	var want := [0, 200, 400, 600, 800].map(func(ms: int) -> int: return int(round(ms * 0.001 * rate)))
	check("a 150 ms graph-scope Cooldown passes every other 100 ms repeat on the exact frame", on == want, "%s, expected %s" % [on, want])


# 10. Trigger Repeat fires on round(k * interval): no drift from rounding each interval.
func _trigger_repeat_no_drift() -> void:
	var g := _make([["on_play", {}], ["trigger_repeat", {"interval": 33.3, "count": 30.0}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "fire", 2, "pick"], [2, "picked", 3, "play"], [2, "clip", 3, "clip"], [3, "audio", 4, "audio"]])
	var on := _onsets(g.render_voice({}, int(rate * 1.1))).map(func(f: int) -> int: return f - lead)
	var worst := 0
	for k in on.size():
		worst = maxi(worst, absi(on[k] - int(round(k * 33.3 * 0.001 * rate))))
	check("Trigger Repeat lands within a frame of k x 33.3 ms after 30 fires", on.size() == 30 and worst <= 1, "%d fires, worst %d frames" % [on.size(), worst])


# 5. While a voice of the graph plays, seed -1 renders use a private state
# (from the graph's seed) and don't advance the playing one; once nothing
# plays they continue the graph's state again.
func _offline_random_is_private() -> void:
	var g := _make([["on_play", {}], ["clip_sequence", {"clips": [TONE_A, TONE_B], "loop": true}], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "next"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	var pb: AudioStreamPlayback = g.instantiate_playback()
	pb.start(0.0)
	_mix(pb, 1024)
	var a := g.render_voice({}, 8000)
	var b := g.render_voice({}, 8000)
	check("seed -1 renders while a voice plays don't share (or move) its state", a == b)
	pb.stop()
	pb = null
	var c := g.render_voice({}, 8000)
	var d := g.render_voice({}, 8000)
	check("seed -1 renders continue the graph's state when nothing plays", c != d)


# 7. Effects give the same samples at block sizes 64, 128 and 256.
func _block_size_identity() -> void:
	var seq := ["step_sequencer", {"clock": "internal", "subdivision": "1/16", "bpm": 240.0, "steps": 4, "pattern": [true, true, true, true], "values": [300.0, 5000.0, 800.0, 2500.0]}]
	var cases := {
		"filter (moving cutoff)": _through("filter", {"resonance": 4.0}, [seq], [[0, "fire", 4, "start"], [4, "value", 2, "cutoff"]]),
		"phaser": _through("phaser", {}),
		"chorus": _through("chorus", {}),
		"flanger": _through("flanger", {}),
		"compressor": _through("compressor", {"threshold": -30.0}),
		"pitch shift": _through("pitch_shift", {"pitch": 5.0}),
		"eq": _through("eq", {"low_gain": 6.0, "mid_gain": -4.0, "high_gain": 3.0}),
	}
	for name in cases:
		var g: WaveGraph = cases[name]
		var renders := []
		for block in [64, 128, 256]:
			g.block_size = block
			renders.append(g.render_voice({}, int(rate * 0.8), [], 1))
		var worst := 0.0
		for r in renders:
			for i in mini(r.size(), renders[2].size()):
				worst = maxf(worst, (r[i] - renders[2][i]).length())
		check("%s: identical at block sizes 64, 128, 256" % name, worst < 1e-6 and renders[0].size() == renders[2].size(), "max difference %.9f" % worst)


# 12. A voice near the virtual threshold doesn't flip: 3 dB of hysteresis.
func _virtual_hysteresis() -> void:
	var g := _make([["on_play", {}], ["oscillator", {}], ["output", {}]], [[0, "fire", 1, "play"], [1, "audio", 2, "audio"]])
	g.virtualize = true
	var threshold := db_to_linear(WaveGraphMixer.get_singleton().virtual_threshold_db)
	var pb: AudioStreamPlayback = g.instantiate_playback()
	pb.start(0.0)
	pb.set_audibility(threshold * 0.9)
	_mix(pb, 1024)
	check("below the threshold the voice is virtual", pb.is_virtual())
	pb.set_audibility(threshold * 1.2) # above the threshold, inside the 3 dB band
	_mix(pb, 1024)
	check("just above the threshold it stays virtual (hysteresis)", pb.is_virtual())
	pb.set_audibility(threshold * 1.5)
	_mix(pb, 1024)
	check("3 dB above the threshold it becomes real", not pb.is_virtual())
	pb.set_audibility(threshold * 1.2)
	_mix(pb, 1024)
	check("inside the band it stays real", not pb.is_virtual())
	pb.stop()


# 11. The callback that ends a voice zero-fills what it didn't write.
func _end_zero_fill() -> void:
	var g := _make([["on_play", {}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	var pb: AudioStreamPlayback = g.instantiate_playback()
	pb.start(0.0)
	var out := pb.mix_audio(1.0, 4096)
	var tail_zero := true
	var end := int(rate * 0.003)
	for i in range(end, out.size()):
		tail_zero = tail_zero and out[i] == Vector2.ZERO
	check("a voice ending inside a callback leaves silence after its end", tail_zero and _all_finite(out) and not pb.is_playing(), "%d frames" % out.size())
