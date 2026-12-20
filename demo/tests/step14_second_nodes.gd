extends WGTest
## Phase 1, step 14: the second node set. Timing, probability and transitions
## are each tested on their own: Trigger Delay and Trigger Repeat land on the
## exact sample, Chance passes at its probability, Cooldown blocks repeats,
## Switch and Compare route, Curve and Ramp shape values, Clip Sequence steps
## across voices, Noise starts and stops.

const CLICK := "res://tests/fixtures/click_2ms.wav"
const TONE_A := "res://tests/fixtures/tone_gravel_300hz.wav"
const TONE_B := "res://tests/fixtures/tone_concrete_500hz.wav"
var rate := 44100.0
var lead := 0 # frames from a click's start to where its onset is detected


func _ready() -> void:
	test_name = "STEP14"
	rate = AudioServer.get_mix_rate()
	var plain := _make([["on_play", {}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	lead = _onsets(plain[0].render_voice({}, 4000))[0]
	check("a click played at once is detected within 3 frames", lead <= 3, str(lead))
	_trigger_delay()
	_trigger_repeat()
	_chance()
	_cooldown()
	_switch_and_compare()
	_curve()
	_ramp_transition()
	_clip_sequence()
	_noise()
	finish()


## Builds a graph from [type, {properties}] entries and [from, pin, to, pin]
## wires (indices into the node list). Returns [graph, ids].
func _make(nodes: Array, wires: Array, inputs := []) -> Array:
	var g := WaveGraph.new()
	for input in inputs:
		g.add_input(input[0], input[1], input[2])
		if input.size() > 3:
			for k in input[3]:
				g.set_input_property(input[0], k, input[3][k])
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
	check("%s graph compiles" % [nodes.map(func(n: Array) -> String: return n[0]).filter(func(t: String) -> bool: return not t in ["on_play", "output", "play_clip", "input"])], g.compile(), str(g.get_diagnostics()))
	return [g, ids]


## Frames where a click starts (signal after at least 200 silent frames).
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


func _trigger_delay() -> void:
	var r := _make([["on_play", {}], ["trigger_delay", {"time": 250.0}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "trigger"], [1, "fire", 2, "pick"], [2, "picked", 3, "play"], [2, "clip", 3, "clip"], [3, "audio", 4, "audio"]])
	var out: PackedVector2Array = r[0].render_voice({}, int(rate))
	var on := _onsets(out).map(func(f: int) -> int: return f - lead)
	var want := int(round(0.25 * rate))
	check("Trigger Delay fires on the exact frame", on == [want], "%s, expected [%d]" % [on, want])
	check("the voice lives through the wait and ends after the click", out.size() > want and out.size() < want + 200, "%d frames" % out.size())


func _trigger_repeat() -> void:
	var r := _make([["on_play", {}], ["trigger_repeat", {"interval": 100.0, "count": 5.0}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "fire", 2, "pick"], [2, "picked", 3, "play"], [2, "clip", 3, "clip"], [3, "audio", 4, "audio"]])
	r[0].block_size = 64 # timing must not depend on the block size
	var on := _onsets(r[0].render_voice({}, int(rate))).map(func(f: int) -> int: return f - lead)
	var step := int(round(0.1 * rate))
	var want := range(5).map(func(i: int) -> int: return i * step)
	check("Trigger Repeat fires Count times at exact intervals", on == want, "%s, expected %s" % [on, want])

	# Stop cancels pending repeats: stop after 350 ms.
	var s := _make([["on_play", {}], ["trigger_repeat", {"interval": 100.0}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}], ["trigger_delay", {"time": 350.0}]],
		[[0, "fire", 1, "start"], [0, "fire", 5, "trigger"], [5, "fire", 1, "stop"], [1, "fire", 2, "pick"], [2, "picked", 3, "play"], [2, "clip", 3, "clip"], [3, "audio", 4, "audio"]])
	var out: PackedVector2Array = s[0].render_voice({}, int(rate * 2))
	check("Stop ends the repeat and the voice", _onsets(out).size() == 4 and out.size() < int(0.36 * rate), "%d clicks, %d frames" % [_onsets(out).size(), out.size()])


func _chance() -> void:
	for p in [0.0, 0.5, 1.0]:
		var r := _make([["on_play", {}], ["trigger_repeat", {"interval": 10.0, "count": 400.0}], ["chance", {"probability": p}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
			[[0, "fire", 1, "start"], [1, "fire", 2, "trigger"], [2, "passed", 3, "pick"], [3, "picked", 4, "play"], [3, "clip", 4, "clip"], [4, "audio", 5, "audio"]])
		var n := _onsets(r[0].render_voice({}, int(rate * 5))).size()
		var lo := int(400 * p - 40) if p == 0.5 else int(400 * p)
		var hi := int(400 * p + 40) if p == 0.5 else int(400 * p)
		check("Chance %.1f passes about %d of 400" % [p, int(400 * p)], n >= lo and n <= hi, "%d passed" % n)


func _cooldown() -> void:
	# Repeats every 50 ms into a 120 ms cooldown (voice scope): passes at 0, 150, 300, 450 ms.
	var r := _make([["on_play", {}], ["trigger_repeat", {"interval": 50.0, "count": 10.0}], ["cooldown", {"time": 120.0, "scope": "voice"}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "fire", 2, "trigger"], [2, "passed", 3, "pick"], [3, "picked", 4, "play"], [3, "clip", 4, "clip"], [4, "audio", 5, "audio"]])
	var on := _onsets(r[0].render_voice({}, int(rate))).map(func(f: int) -> int: return f - lead)
	var want := [0, 150, 300, 450].map(func(ms: int) -> int: return int(round(ms * 0.001 * rate)))
	check("Cooldown blocks repeats inside its time", on == want, "%s, expected %s" % [on, want])

	# Graph scope: separate voices (like rapid UI clicks) share the cooldown.
	var g := _make([["on_play", {}], ["cooldown", {"time": 500.0}], ["random_clip", _click_set()], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "trigger"], [1, "passed", 2, "pick"], [2, "picked", 3, "play"], [2, "clip", 3, "clip"], [3, "audio", 4, "audio"]])
	var first := _onsets(g[0].render_voice({}, 4000)).size()
	var second := _onsets(g[0].render_voice({}, 4000)).size()
	check("graph-scope Cooldown blocks a second voice", first == 1 and second == 0, "%d then %d clicks" % [first, second])


func _switch_and_compare() -> void:
	var r := _make([["on_play", {}], ["input", {"input": "speed"}], ["compare", {"op": "greater", "b": 0.5}], ["switch", {}],
			["random_clip", {"sets": [{"clips": [TONE_A]}]}], ["random_clip", {"sets": [{"clips": [TONE_B]}]}], ["play_clip", {}], ["play_clip", {}], ["mix", {}], ["output", {}]],
		[[0, "fire", 3, "trigger"], [1, "value", 2, "a"], [2, "result", 3, "condition"], [3, "true", 4, "pick"], [3, "false", 5, "pick"],
			[4, "picked", 6, "play"], [4, "clip", 6, "clip"], [5, "picked", 7, "play"], [5, "clip", 7, "clip"], [6, "audio", 8, "a"], [7, "audio", 8, "b"], [8, "audio", 9, "audio"]],
		[["speed", "float", "on_play"]])
	var fast: PackedVector2Array = r[0].render_voice({"speed": 0.8}, 20000)
	var slow: PackedVector2Array = r[0].render_voice({"speed": 0.2}, 20000)
	var f1 := WGTest.measure_frequency(fast, 0, 2000, 18000, rate)
	var f2 := WGTest.measure_frequency(slow, 0, 2000, 18000, rate)
	check("Compare + Switch take the True branch", absf(f1 - 300.0) < 3.0, "%.1f Hz" % f1)
	check("and the False branch", absf(f2 - 500.0) < 3.0, "%.1f Hz" % f2)


func _curve() -> void:
	# speed -> Curve (0,0)(0.5,1)(1,0) -> Gain on a steady tone.
	var r := _make([["on_play", {}], ["random_clip", {"sets": [{"clips": [TONE_A]}]}], ["play_clip", {}], ["input", {"input": "speed"}], ["curve", {"points": [0.0, 0.0, 0.5, 1.0, 1.0, 0.0]}], ["gain", {}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 5, "audio"], [3, "value", 4, "x"], [4, "y", 5, "gain"], [5, "audio", 6, "audio"]],
		[["speed", "float", "on_play"]])
	var levels := []
	for s in [0.0, 0.25, 0.5, 0.75, 1.0]:
		levels.append(snappedf(WGTest.peak(r[0].render_voice({"speed": s}, 20000)) / 0.5, 0.01))
	check("Curve maps through its points", levels == [0.0, 0.5, 1.0, 0.5, 0.0], str(levels))


func _ramp_transition() -> void:
	# A transition: Crossfade from tone A to tone B driven by a Ramp (200 ms).
	var r := _make([["on_play", {}], ["random_clip", {"sets": [{"clips": [TONE_A]}]}], ["random_clip", {"sets": [{"clips": [TONE_B]}]}], ["play_clip", {}], ["play_clip", {}],
			["input", {"input": "blend"}], ["ramp", {"time": 200.0}], ["crossfade", {}], ["output", {}]],
		[[0, "fire", 1, "pick"], [0, "fire", 2, "pick"], [1, "picked", 3, "play"], [1, "clip", 3, "clip"], [2, "picked", 4, "play"], [2, "clip", 4, "clip"],
			[3, "audio", 7, "a"], [4, "audio", 7, "b"], [5, "value", 6, "target"], [6, "value", 7, "mix"], [7, "audio", 8, "audio"]],
		[["blend", "float", "continuous", {"smoothing_ms": 0.0}]])
	var at := int(0.5 * rate)
	var out: PackedVector2Array = r[0].render_voice({"blend": 0.0}, int(1.2 * rate), [{"frame": at, "input": "blend", "value": 1.0}])
	var before := WGTest.measure_frequency(out, 0, int(0.1 * rate), at - 500, rate)
	var after := WGTest.measure_frequency(out, 0, at + int(0.25 * rate), int(1.1 * rate), rate)
	check("Ramp + Crossfade move from A to B", absf(before - 300.0) < 3.0 and absf(after - 500.0) < 3.0, "%.1f Hz then %.1f Hz" % [before, after])
	# Midway through the 200 ms ramp both tones are present at equal power.
	var mid := WGTest.peak(out.slice(at + int(0.09 * rate), at + int(0.11 * rate)))
	check("the transition is smooth (equal-power midpoint)", mid > 0.45 and mid < 0.75, "peak %.3f" % mid)


func _clip_sequence() -> void:
	var r := _make([["on_play", {}], ["clip_sequence", {"clips": [TONE_A, TONE_B, CLICK]}], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "next"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	var g: WaveGraph = r[0]
	g.reset_random()
	var lengths := []
	for i in 4:
		lengths.append(g.render_voice({}, 200000).size())
	var a := int(round(3.0 * rate))
	var click := int(round(0.002 * rate))
	check("Clip Sequence steps across voices and loops", absi(lengths[0] - a) <= 2 and absi(lengths[1] - a) <= 2 and absi(lengths[2] - click) <= 2 and absi(lengths[3] - a) <= 2, str(lengths))


func _noise() -> void:
	var r := _make([["on_play", {}], ["noise", {"level": 0.5}], ["trigger_delay", {"time": 300.0}], ["output", {}]],
		[[0, "fire", 1, "start"], [0, "fire", 2, "trigger"], [2, "fire", 1, "stop"], [1, "audio", 3, "audio"]])
	var g: WaveGraph = r[0]
	g.reset_random()
	var out := g.render_voice({}, int(rate))
	var rms := 0.0
	for f in out:
		rms += f.x * f.x
	rms = sqrt(rms / maxf(out.size(), 1))
	var over := out.size() - int(round(0.3 * rate))
	check("Noise runs until Stop, fades out over 3 ms, then the voice ends", over >= 0 and over <= int(round(0.003 * rate)) + 1, "%d frames" % out.size())
	check("white noise at level 0.5 has the right loudness", absf(rms - 0.5 / sqrt(3.0)) < 0.02, "rms %.3f" % rms)
	g.reset_random()
	check("noise is seeded: same seed, same noise", g.render_voice({}, int(rate)) == out)
