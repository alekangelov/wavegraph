extends WGTest
## Phase 2, step 20: nodes added for the examples, each with a fixture and a
## performance check. Loop Clip (seamless loops, pitch glides without
## retriggering, Stop fades out), Reverb (tail), Limiter (ceiling),
## Distortion (drive), EQ (shelves and peak), State Blend (state transitions).

const LOOP := "res://tests/fixtures/tone_loop_317hz.wav"
const CLICK := "res://tests/fixtures/click_2ms.wav"
const TONE_A := "res://tests/fixtures/tone_gravel_300hz.wav"
const TONE_B := "res://tests/fixtures/tone_concrete_500hz.wav"
var rate := 44100.0
var perf := {}


func _ready() -> void:
	test_name = "STEP20"
	rate = AudioServer.get_mix_rate()
	_loop_clip()
	_reverb()
	_limiter()
	_distortion()
	_eq()
	_state_blend()
	print("STEP20 BASELINE cost per second of audio (one voice): ", ", ".join(perf.keys().map(func(k: String) -> String: return "%s %.0f us" % [k, perf[k]])))
	check_time("every new node costs under 1% of a core per voice", perf.values().max(), 10000.0, str(perf))
	finish()


## [type, props] nodes and [from, pin, to, pin] wires; a "source" shorthand
## plays CLIP-like files via Random Clip -> Play Clip.
func _make(nodes: Array, wires: Array, inputs := []) -> WaveGraph:
	var g := WaveGraph.new()
	for input in inputs:
		g.add_input(input[0], input[1], input[2])
		for k in (input[3] if input.size() > 3 else {}):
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
	g.random_seed = 3
	check("graph with %s compiles" % nodes[nodes.size() - 2][0], g.compile(), str(g.get_diagnostics()))
	return g


## A one-shot source: On Play -> Random Clip(path) -> Play Clip. Wires use
## index 2 as the source's audio. Extra nodes start at index 3.
func _one_shot(path: String, extra: Array, wires: Array, inputs := []) -> WaveGraph:
	return _make([["on_play", {}], ["random_clip", {"sets": [{"clips": [path]}]}], ["play_clip", {}]] + extra,
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"]] + wires, inputs)


## Best of three renders, so one preempted run doesn't count.
func _cost(name: String, g: WaveGraph, inputs := {}) -> void:
	for i in 3:
		var t := Time.get_ticks_usec()
		var out := g.render_voice(inputs, int(rate * 5))
		var seconds := maxf(out.size() / rate, 0.001)
		perf[name] = minf(perf.get(name, INF), (Time.get_ticks_usec() - t) / seconds)


func _max_step(f: PackedVector2Array, from := 0, to := -1) -> float:
	var m := 0.0
	to = f.size() if to < 0 else to
	for i in range(maxi(from, 1), to):
		m = maxf(m, absf(f[i].x - f[i - 1].x))
	return m


func _loop_clip() -> void:
	var g := _make([["on_play", {}], ["random_clip", {"sets": [{"clips": [LOOP]}]}], ["loop_clip", {"crossfade": 30.0}], ["input", {"input": "rpm"}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [3, "value", 2, "pitch"], [2, "audio", 4, "audio"]],
		[["rpm", "float", "continuous", {"min": -24.0, "max": 24.0, "smoothing_ms": 50.0}]])
	var out := g.render_voice({"rpm": 0.0}, int(4 * rate), [{"frame": int(2 * rate), "input": "rpm", "value": 12.0}])
	check("Loop Clip keeps playing past its clip's length", out.size() == int(4 * rate), "%d frames" % out.size())
	var before := WGTest.measure_frequency(out, 0, int(0.2 * rate), int(1.9 * rate), rate)
	var after := WGTest.measure_frequency(out, 0, int(2.3 * rate), int(3.9 * rate), rate)
	check("pitch follows the control without restarting", absf(before - 317.0) < 3.0 and absf(after - 634.0) < 6.0, "%.1f Hz then %.1f Hz" % [before, after])
	var smooth := 0.5 * TAU * 634.0 / rate * 1.6
	check("no clicks at loop seams or pitch changes", _max_step(out) < smooth, "largest step %.4f (limit %.4f)" % [_max_step(out), smooth])
	_cost("loop_clip", g, {"rpm": 0.0})

	var s := _make([["on_play", {}], ["random_clip", {"sets": [{"clips": [LOOP]}]}], ["loop_clip", {}], ["trigger_delay", {"time": 1500.0}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [0, "fire", 3, "trigger"], [3, "fire", 2, "stop"], [2, "audio", 4, "audio"]])
	var stopped := s.render_voice({}, int(4 * rate))
	check("Stop fades out over 20 ms and ends the voice", absi(stopped.size() - int(round(1.52 * rate))) <= 2 and absf(stopped[stopped.size() - 1].x) < 0.01, "%d frames" % stopped.size())


func _reverb() -> void:
	var g := _one_shot(CLICK, [["reverb", {"room": 0.8, "mix": 0.5}], ["output", {}]], [[2, "audio", 3, "audio"], [3, "audio", 4, "audio"]])
	var out := g.render_voice({}, int(12 * rate))
	var tail := WGTest.peak(out.slice(int(0.1 * rate), int(0.3 * rate)))
	check("Reverb rings after the sound ends", tail > 0.005, "tail peak %.4f" % tail)
	check("and the voice ends when it has died away", out.size() > int(0.5 * rate) and out.size() < int(10 * rate), "%.2f s" % (out.size() / rate))
	var dry := _one_shot(CLICK, [["reverb", {"mix": 0.0}], ["output", {}]], [[2, "audio", 3, "audio"], [3, "audio", 4, "audio"]]).render_voice({}, 4000)
	var plain := _one_shot(CLICK, [["output", {}]], [[2, "audio", 3, "audio"]]).render_voice({}, 4000)
	var diff := 0.0
	for i in mini(plain.size(), dry.size()):
		diff = maxf(diff, absf(plain[i].x - dry[i].x))
	check("Mix 0 is the dry sound", diff < 1e-6, str(diff))
	_cost("reverb", g)


func _limiter() -> void:
	var g := _one_shot(TONE_A, [["gain", {"gain": 4.0}], ["limiter", {"ceiling": -1.0}], ["output", {}]], [[2, "audio", 3, "audio"], [3, "audio", 4, "audio"], [4, "audio", 5, "audio"]])
	var out := g.render_voice({}, int(rate))
	var p := WGTest.peak(out)
	check("Limiter keeps a 2.0 peak under -1 dB", p <= db_to_linear(-1.0) + 1e-4 and p > 0.8, "peak %.4f (ceiling %.4f)" % [p, db_to_linear(-1.0)])
	_cost("limiter", g)


func _distortion() -> void:
	var g := _one_shot(TONE_A, [["distortion", {"drive": 24.0}], ["output", {}]], [[2, "audio", 3, "audio"], [3, "audio", 4, "audio"]])
	var out := g.render_voice({}, int(rate))
	var rms := 0.0
	for f in out:
		rms += f.x * f.x
	rms = sqrt(rms / out.size())
	var crest := WGTest.peak(out) / rms
	check("Distortion squares off a sine (crest factor near 1)", crest < 1.15, "crest %.3f (a sine is 1.414)" % crest)
	check("and stays in range", WGTest.peak(out) <= 1.01)
	_cost("distortion", g)


func _eq() -> void:
	var flat := _one_shot(TONE_A, [["eq", {}], ["output", {}]], [[2, "audio", 3, "audio"], [3, "audio", 4, "audio"]]).render_voice({}, int(0.5 * rate))
	var plain := _one_shot(TONE_A, [["output", {}]], [[2, "audio", 3, "audio"]]).render_voice({}, int(0.5 * rate))
	var diff := 0.0
	for i in mini(flat.size(), plain.size()):
		diff = maxf(diff, absf(flat[i].x - plain[i].x))
	check("EQ at 0 dB is transparent", diff < 1e-4, str(diff))
	var boosted := _one_shot(TONE_A, [["eq", {"low_freq": 1000.0, "low_gain": 12.0}], ["output", {}]], [[2, "audio", 3, "audio"], [3, "audio", 4, "audio"]])
	var ratio := WGTest.peak(boosted.render_voice({}, int(0.5 * rate)).slice(int(0.1 * rate))) / WGTest.peak(plain.slice(int(0.1 * rate)))
	check("a +12 dB low shelf lifts a 300 Hz tone about 4x", ratio > 3.0 and ratio < 4.3, "%.2fx" % ratio)
	var cut := _one_shot(TONE_B, [["eq", {"mid_freq": 500.0, "mid_gain": -24.0, "mid_q": 2.0}], ["output", {}]], [[2, "audio", 3, "audio"], [3, "audio", 4, "audio"]])
	var notch := WGTest.peak(cut.render_voice({}, int(0.5 * rate)).slice(int(0.1 * rate))) / 0.5
	check("a -24 dB peak at 500 Hz cuts a 500 Hz tone", notch < 0.1, "%.3fx" % notch)
	_cost("eq", boosted)


func _state_blend() -> void:
	var g := _make([["on_play", {}], ["random_clip", {"sets": [{"clips": [TONE_A]}]}], ["random_clip", {"sets": [{"clips": [TONE_B]}]}], ["play_clip", {}], ["play_clip", {}],
			["input", {"input": "place"}], ["state_blend", {"time": 500.0}], ["output", {}]],
		[[0, "fire", 1, "pick"], [0, "fire", 2, "pick"], [1, "picked", 3, "play"], [1, "clip", 3, "clip"], [2, "picked", 4, "play"], [2, "clip", 4, "clip"],
			[3, "audio", 6, "a"], [4, "audio", 6, "b"], [5, "value", 6, "state"], [6, "audio", 7, "audio"]],
		[["place", "enum", "continuous", {"options": PackedStringArray(["Forest", "Cave"])}]])
	var at := int(1.0 * rate)
	var out := g.render_voice({"place": 0}, int(2.5 * rate), [{"frame": at, "input": "place", "value": 1}])
	var before := WGTest.measure_frequency(out, 0, int(0.1 * rate), at - 100, rate)
	var after := WGTest.measure_frequency(out, 0, at + int(0.6 * rate), int(2.4 * rate), rate)
	check("State Blend moves to the new state", absf(before - 300.0) < 3.0 and absf(after - 500.0) < 3.0, "%.1f Hz then %.1f Hz" % [before, after])
	var mid := WGTest.peak(out.slice(at + int(0.24 * rate), at + int(0.26 * rate)))
	check("over a smooth equal-power crossfade", mid > 0.5 and mid < 0.75 and _max_step(out) < 0.06, "midpoint peak %.3f" % mid)
	_cost("state_blend", g, {"place": 0})
