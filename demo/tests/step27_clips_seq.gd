extends WGTest
## Light clip editing (trim, fades, gain, normalize, reverse, loop regions,
## Play Clip loop mode), the Step Sequencer and Euclidean Rhythm nodes.

var rate := 44100.0
var frames := 0 # a 1 s test clip after decoding (Godot's WAV playback keeps a few frames back)
var DC := "user://step27_dc.tres" # 1 s at 0.5
var RAMP := "user://step27_ramp.tres" # 1 s rising 0 -> 0.9
var SINE := "user://step27_sine.tres" # 1 s, 220 Hz at 0.5
var PARTS := "user://step27_parts.tres" # 0.2 s at 0.2, 0.4 s at 0.5, 0.4 s at 0.8
var BLIP := "user://step27_blip.tres" # 2048 frames at 0.5


func _ready() -> void:
	test_name = "STEP27"
	rate = AudioServer.get_mix_rate()
	_make_clips()
	frames = roundi(WaveGraph.get_clip_length(DC) * rate)
	check("test clips decode to about 1 s", absf(frames - rate) < 16, "%d frames" % frames)
	_trim_and_fades()
	_gain_normalize_reverse()
	_loop_regions()
	_loop_mode()
	_defaults_unchanged()
	_step_sequencer()
	_euclidean()
	finish()


# --- fixtures ---------------------------------------------------------------

func _save_clip(path: String, frames: int, fn: Callable) -> void:
	var data := PackedByteArray()
	data.resize(frames * 4)
	for i in frames:
		var v := clampi(int(round(float(fn.call(i)) * 32767.0)), -32768, 32767)
		data.encode_s16(i * 4, v)
		data.encode_s16(i * 4 + 2, v)
	var w := AudioStreamWAV.new()
	w.format = AudioStreamWAV.FORMAT_16_BITS
	w.stereo = true
	w.mix_rate = int(rate)
	w.data = data
	ResourceSaver.save(w, path)


func _make_clips() -> void:
	var n := int(rate)
	_save_clip(DC, n, func(_i: int) -> float: return 0.5)
	_save_clip(RAMP, n, func(i: int) -> float: return 0.9 * float(i) / n)
	_save_clip(SINE, n, func(i: int) -> float: return 0.5 * sin(TAU * 220.0 * i / rate))
	_save_clip(PARTS, n, func(i: int) -> float: return 0.2 if i < int(rate * 0.2) else (0.5 if i < int(rate * 0.6) else 0.8))
	_save_clip(BLIP, 2048, func(_i: int) -> float: return 0.5)


## nodes: [type, props]; wires: [from, pin, to, pin]. Node 0 is On Play.
func _make(nodes: Array, wires: Array, seed := 9) -> WaveGraph:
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
	g.random_seed = seed
	return g


## On Play -> Clip Sequence -> Play Clip -> Output, with settings on either node.
func _clip_graph(clip: String, seq_settings := {}, play_props := {}, stop_after := -1.0, loop_clip := false) -> WaveGraph:
	var seq := {"clips": [clip]}
	if not seq_settings.is_empty():
		seq["clip_settings"] = {clip: seq_settings}
	var nodes := [["on_play", {}], ["clip_sequence", seq], ["loop_clip" if loop_clip else "play_clip", play_props], ["output", {}]]
	var wires := [[0, "fire", 1, "next"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]]
	if stop_after >= 0.0:
		nodes.append(["trigger_delay", {"time": stop_after * 1000.0}])
		wires.append([0, "fire", 4, "trigger"])
		wires.append([4, "fire", 2, "stop"])
	var g := _make(nodes, wires)
	check("%s graph compiles" % clip.get_file(), g.compile(), str(g.get_diagnostics()))
	return g


static func _at(f: PackedVector2Array, i: int) -> float:
	return f[clampi(i, 0, f.size() - 1)].x


static func _max_step(f: PackedVector2Array, from := 1, to := -1) -> float:
	var m := 0.0
	for i in range(maxi(from, 1), f.size() if to < 0 else mini(to, f.size())):
		m = maxf(m, absf(f[i].x - f[i - 1].x))
	return m


## Frames where the left channel first rises above `level`.
static func _onsets(f: PackedVector2Array, level := 0.1) -> Array:
	var out := []
	var prev := 0.0
	for i in f.size():
		var v := absf(f[i].x)
		if v > level and prev <= level:
			out.append(i)
		prev = v
	return out


# --- clip settings ----------------------------------------------------------

func _trim_and_fades() -> void:
	var trim := {"start": 0.25, "end": 0.75}
	var f := _clip_graph(DC, trim).render_voice({}, int(rate * 2))
	check("trim plays exactly end - start", f.size() == roundi(0.5 * rate), "%d frames, expected %d" % [f.size(), roundi(0.5 * rate)])
	check("trimmed audio keeps its level", absf(_at(f, f.size() / 2) - 0.5) < 0.001, "%.4f" % _at(f, f.size() / 2))
	var on_play := _clip_graph(DC, {}, {"clip_settings": {DC: trim}}).render_voice({}, int(rate * 2))
	check("Play Clip's own settings trim the same", on_play.size() == f.size(), "%d" % on_play.size())

	var ms := 100.0
	var n := int(rate * ms / 1000.0)
	var ep := _clip_graph(DC, {"fade_in": ms, "fade_out": ms}).render_voice({}, int(rate * 2))
	check("fades keep the length", ep.size() == frames, "%d" % ep.size())
	check("equal-power fade in starts silent", absf(_at(ep, 0)) < 0.001, "%.4f" % _at(ep, 0))
	check("equal-power fade in is at -3 dB halfway", absf(_at(ep, n / 2) - 0.5 * sin(PI / 4.0)) < 0.004, "%.4f" % _at(ep, n / 2))
	check("full level after the fade in", absf(_at(ep, n + 10) - 0.5) < 0.001)
	check("fade out ends silent", absf(_at(ep, ep.size() - 1)) < 0.001, "%.4f" % _at(ep, ep.size() - 1))
	check("equal-power fade out is at -3 dB halfway", absf(_at(ep, ep.size() - 1 - n / 2) - 0.5 * sin(PI / 4.0)) < 0.004, "%.4f" % _at(ep, ep.size() - 1 - n / 2))
	var lin := _clip_graph(DC, {"fade_in": ms, "fade_curve": "linear"}).render_voice({}, int(rate * 2))
	check("linear fade in is at half level halfway", absf(_at(lin, n / 2) - 0.25) < 0.004, "%.4f" % _at(lin, n / 2))
	check("fades are smooth", _max_step(ep) < 0.01, "%.4f" % _max_step(ep))


func _gain_normalize_reverse() -> void:
	var g6 := _clip_graph(DC, {"gain_db": -6.0206}).render_voice({}, int(rate * 2))
	check("gain -6 dB halves the level", absf(_at(g6, 1000) - 0.25) < 0.001, "%.4f" % _at(g6, 1000))
	var nz := _clip_graph(DC, {"normalize": true}).render_voice({}, int(rate * 2))
	check("normalize raises the peak to 0 dBFS", absf(WGTest.peak(nz) - 1.0) < 0.001, "%.4f" % WGTest.peak(nz))
	var nzg := _clip_graph(DC, {"normalize": true, "gain_db": -6.0206}).render_voice({}, int(rate * 2))
	check("gain applies after normalize", absf(WGTest.peak(nzg) - 0.5) < 0.001, "%.4f" % WGTest.peak(nzg))
	var rv := _clip_graph(RAMP, {"reverse": true}).render_voice({}, int(rate * 2))
	check("reverse keeps the length", rv.size() == frames, "%d" % rv.size())
	check("reverse starts at the clip's end", absf(_at(rv, 0) - 0.9) < 0.002, "%.4f" % _at(rv, 0))
	check("reverse ends at the clip's start", absf(_at(rv, rv.size() - 1)) < 0.002, "%.4f" % _at(rv, rv.size() - 1))
	check("reverse falls throughout", _at(rv, 1000) > _at(rv, 20000) and _at(rv, 20000) > _at(rv, 40000))
	var rt := _clip_graph(RAMP, {"reverse": true, "start": 0.5}).render_voice({}, int(rate * 2))
	check("reverse of a trim plays the trimmed part backwards", rt.size() == frames - roundi(rate * 0.5) and absf(_at(rt, rt.size() - 1) - 0.45) < 0.002, "%d, last %.4f" % [rt.size(), _at(rt, rt.size() - 1)])


func _loop_regions() -> void:
	# Loop Clip over a region that isn't a whole number of cycles.
	var ls := 0.2
	var le := 0.6013
	var xf_ms := 30.0
	var g := _clip_graph(SINE, {}, {"clip_settings": {SINE: {"loop_start": ls, "loop_end": le, "loop_crossfade": xf_ms}}}, 1.5, true)
	var f := g.render_voice({}, int(rate * 3))
	var smooth := 0.5 * TAU * 220.0 / rate * 2.0 # the sine's own steepest step, with headroom for the blend
	check("loop region seam has no discontinuity", _max_step(f, 1, int(rate * 1.4)) < smooth, "largest step %.4f, bound %.4f" % [_max_step(f, 1, int(rate * 1.4)), smooth])
	var xf := int(round(xf_ms * 0.001 * rate))
	var period := roundi(le * rate) - roundi(ls * rate) - xf
	var worst := 0.0
	for i in range(int(rate * 0.7), int(rate * 0.9)):
		worst = maxf(worst, absf(f[i].x - f[i + period].x))
	check("the loop repeats every (loop end - loop start - seam) frames", worst < 0.002, "period %d, worst %.5f" % [period, worst])
	# Without a seam the same region would click.
	var hard := _clip_graph(SINE, {}, {"clip_settings": {SINE: {"loop_start": ls, "loop_end": le, "loop_crossfade": 0.0}}}, 1.5, true)
	var hf := hard.render_voice({}, int(rate * 3))
	check("(a 1-frame seam does jump: the test can see clicks)", _max_step(hf, 1, int(rate * 1.4)) > smooth * 2.0, "%.4f" % _max_step(hf, 1, int(rate * 1.4)))
	# Settings on the source reach Loop Clip too.
	var src := _clip_graph(SINE, {"loop_start": ls, "loop_end": le, "loop_crossfade": xf_ms}, {}, 1.5, true)
	var sf := src.render_voice({}, int(rate * 3))
	var same := sf.size() == f.size()
	for i in range(0, mini(sf.size(), f.size()), 97):
		same = same and is_equal_approx(sf[i].x, f[i].x)
	check("loop settings on Clip Sequence match the same settings on Loop Clip", same)


func _loop_mode() -> void:
	var settings := {"loop_start": 0.2, "loop_end": 0.6, "loop_crossfade": 10.0}
	var stop := 1.5
	var g := _clip_graph(PARTS, settings, {"mode": "loop"}, stop)
	var f := g.render_voice({}, int(rate * 4))
	check("intro plays first", absf(_at(f, int(rate * 0.1)) - 0.2) < 0.002, "%.4f" % _at(f, int(rate * 0.1)))
	var intro_again := false
	var tail_early := false
	for i in range(int(rate * 0.21), int(rate * stop)):
		intro_again = intro_again or absf(f[i].x - 0.2) < 0.01
		tail_early = tail_early or f[i].x > 0.75
	check("the loop region repeats until Stop (no intro, no tail)", not intro_again and not tail_early)
	check("the voice outlives Stop: the pass and the tail play out", f.size() > int(rate * stop) + int(rate * 0.4), "%d frames" % f.size())
	var tail := 0
	for i in range(int(rate * stop), f.size()):
		if absf(f[i].x - 0.8) < 0.002:
			tail += 1
	check("after Stop, the tail after the loop end plays once", absf(tail - (frames - roundi(rate * 0.6))) < 4, "%d frames of tail" % tail)
	check("it ends with the tail", absf(_at(f, f.size() - 1) - 0.8) < 0.002 and f.size() < int(rate * stop) + int(rate * 0.8) + 4)
	# Exact length: the pass Stop lands in ends at the seam, then the tail.
	var xf := roundi(0.010 * rate)
	var period := roundi(0.6 * rate) - roundi(0.2 * rate) - xf
	var t := 0
	var c := 0
	var stop_f := roundi(stop * rate)
	while t < stop_f:
		c += 1
		if c >= roundi(0.6 * rate):
			c -= period
		t += 1
	var remain := frames - c
	if c >= roundi(0.6 * rate) - xf:
		remain = (roundi(0.6 * rate) - c) + (frames - (roundi(0.6 * rate) - period))
	check("intro + loops + tail add up to the exact length", f.size() == stop_f + remain, "%d vs %d" % [f.size(), stop_f + remain])
	var sine := _clip_graph(SINE, {"loop_start": 0.2, "loop_end": 0.6013, "loop_crossfade": 25.0}, {"mode": "loop"}, 1.2)
	var sf := sine.render_voice({}, int(rate * 4))
	var bound := 0.5 * TAU * 220.0 / rate * 2.0
	check("loop mode seams are click-free", _max_step(sf, 1, sf.size() - 2) < bound, "%.4f" % _max_step(sf, 1, sf.size() - 2))
	var once := _clip_graph(PARTS, settings, {}, 0.5)
	var once_len := once.render_voice({}, int(rate * 2)).size() - roundi(0.5 * rate)
	check("once mode stops at once with a 5 ms de-click fade", once_len >= 0 and once_len <= roundi(0.005 * rate) + 1, "%d extra frames" % once_len)


func _defaults_unchanged() -> void:
	var a := _clip_graph(SINE)
	var b := _clip_graph(SINE, {}, {"clip_settings": {SINE: {}}})
	var c := _clip_graph(SINE, {"start": 0.0, "end": 0.0, "gain_db": 0.0, "reverse": false})
	var fa := a.render_voice({}, int(rate * 2))
	var fb := b.render_voice({}, int(rate * 2))
	var fc := c.render_voice({}, int(rate * 2))
	check("empty or default settings render bit-identical", fa == fb and fa == fc, "%d %d %d" % [fa.size(), fb.size(), fc.size()])
	var g := WaveGraph.new()
	var pc := g.add_node("play_clip", Vector2.ZERO)
	check("Play Clip defaults to once mode with no settings", g.get_node_property(pc, "mode") == "once" and (g.get_node_property(pc, "clip_settings") as Dictionary).is_empty())
	var lc := _clip_graph(SINE, {}, {}, 0.5, true)
	var lc2 := _clip_graph(SINE, {}, {"clip_settings": {}}, 0.5, true)
	check("Loop Clip without settings renders the same", lc.render_voice({}, int(rate)) == lc2.render_voice({}, int(rate)))


# --- rhythm -----------------------------------------------------------------

func _seq_graph(props: Dictionary, bpm := 120.0, swing := 0.0, seed := 9) -> WaveGraph:
	var p := props.duplicate()
	p["bpm"] = bpm
	p["swing"] = swing
	var g := _make([["on_play", {}], ["step_sequencer", p], ["clip_sequence", {"clips": [BLIP]}], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "trigger", 2, "next"], [2, "picked", 3, "play"], [2, "clip", 3, "clip"], [3, "audio", 4, "audio"]], seed)
	check("sequencer graph compiles", g.compile(), str(g.get_diagnostics()))
	return g


func _all_on(n: int) -> Array:
	var a := []
	for i in n:
		a.append(1)
	return a


func _step_sequencer() -> void:
	var interval := 60.0 / 120.0 * 0.25 * rate
	var g := _seq_graph({"clock": "internal", "subdivision": "1/16", "steps": 16, "pattern": _all_on(16)})
	var f := g.render_voice({}, int(rate * 2.05))
	var on := _onsets(f)
	var exact := on.size() == 17
	for k in on.size():
		exact = exact and on[k] - on[0] == int(floor(k * interval + 0.5))
	check("internal clock 120 BPM 1/16 lands every step on its exact frame", exact, "%d steps, first %s" % [on.size(), str(on.slice(0, 4))])
	var sw := _seq_graph({"clock": "internal", "subdivision": "1/16", "steps": 16, "pattern": _all_on(16)}, 120.0, 0.5)
	var so := _onsets(sw.render_voice({}, int(rate * 1.05)))
	var swung := so.size() >= 8
	for k in mini(so.size(), 8):
		var expect := k * interval + (0.25 * interval if k % 2 == 1 else 0.0)
		swung = swung and so[k] - so[0] == int(floor(expect + 0.5))
	check("swing 0.5 delays odd steps by a quarter step", swung, str(so.slice(0, 4)))
	var tri := _seq_graph({"clock": "internal", "subdivision": "1/8t", "steps": 4, "pattern": [1, 0, 1, 0]})
	var to := _onsets(tri.render_voice({}, int(rate * 1.0)))
	check("pattern and triplet subdivision", to.size() >= 3 and to[1] - to[0] == int(floor(2.0 * rate / 6.0 + 0.5)), str(to.slice(0, 3)))
	# Probability: deterministic with the seed.
	var probs := []
	for i in 16:
		probs.append(0.5)
	var pa := _onsets(_seq_graph({"clock": "internal", "steps": 16, "pattern": _all_on(16), "probability": probs}, 120.0, 0.0, 5).render_voice({}, int(rate * 2.0)))
	var pb := _onsets(_seq_graph({"clock": "internal", "steps": 16, "pattern": _all_on(16), "probability": probs}, 120.0, 0.0, 5).render_voice({}, int(rate * 2.0)))
	var pc := _onsets(_seq_graph({"clock": "internal", "steps": 16, "pattern": _all_on(16), "probability": probs}, 120.0, 0.0, 6).render_voice({}, int(rate * 2.0)))
	check("probability drops some steps", pa.size() > 2 and pa.size() < 15, "%d of 16" % pa.size())
	check("probability is deterministic with the seed", pa == pb)
	check("another seed gives another pattern", pa != pc)
	# External clock, with values on a Gain.
	var g2 := _make([["on_play", {}], ["trigger_repeat", {"interval": 100.0, "count": 8}],
		["step_sequencer", {"steps": 4, "pattern": [1, 0, 1, 1], "values": [1.0, 0.0, 0.5, 0.25]}],
		["clip_sequence", {"clips": [BLIP]}], ["play_clip", {}], ["gain", {}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "fire", 2, "clock"], [2, "trigger", 3, "next"], [3, "picked", 4, "play"], [3, "clip", 4, "clip"],
		[4, "audio", 5, "audio"], [2, "value", 5, "gain"], [5, "audio", 6, "audio"]])
	check("external clock graph compiles", g2.compile(), str(g2.get_diagnostics()))
	var ef := g2.render_voice({}, int(rate * 1.0))
	var eo := _onsets(ef, 0.05)
	var hop := ms_frames(100.0)
	check("external clock plays steps 0, 2, 3 of each bar", eo.size() == 6 and eo[1] - eo[0] == 2 * hop and eo[2] - eo[0] == 3 * hop and eo[3] - eo[0] == 4 * hop, str(eo))
	if eo.size() == 6:
		var lv := [absf(ef[eo[0] + 1000].x), absf(ef[eo[1] + 1000].x), absf(ef[eo[2] + 1000].x)]
		check("Value follows the step", absf(lv[0] - 0.5) < 0.02 and absf(lv[1] - 0.25) < 0.02 and absf(lv[2] - 0.125) < 0.02, str(lv))


func ms_frames(ms: float) -> int:
	return int(round(ms * 0.001 * rate))


func _pattern_text(p: PackedInt32Array) -> String:
	var s := ""
	for v in p:
		s += "x" if v else "."
	return s


func _euclidean() -> void:
	var table := {
		[3, 8]: "x..x..x.", [5, 8]: "x.xx.xx.", [2, 5]: "x.x..", [3, 4]: "x.xx", [4, 9]: "x.x.x.x..",
		[5, 12]: "x..x.x..x.x.", [7, 16]: "x..x.x.x..x.x.x.", [9, 16]: "x.xx.x.x.xx.x.x.", [13, 24]: "x.xx.x.x.x.x.xx.x.x.x.x.",
		[4, 16]: "x...x...x...x...", [0, 5]: ".....", [5, 5]: "xxxxx",
	}
	var all_ok := true
	var bad := []
	for kn: Array in table:
		var got := _pattern_text(WaveGraph.euclidean_pattern(kn[0], kn[1], 0))
		if got != table[kn]:
			all_ok = false
			bad.append("E(%d,%d)=%s" % [kn[0], kn[1], got])
	check("Bjorklund patterns match the published tables", all_ok, ", ".join(bad))
	check("rotation turns the pattern left", _pattern_text(WaveGraph.euclidean_pattern(3, 8, 1)) == "..x..x.x")
	# The node: clocked 16 times, E(3,8) fires on steps 0 3 6 8 11 14; Accent on 0 and 8.
	for out_pin in ["trigger", "accent"]:
		var g := _make([["on_play", {}], ["trigger_repeat", {"interval": 50.0, "count": 16}], ["euclidean", {"pulses": 3, "steps": 8}],
			["clip_sequence", {"clips": [BLIP]}], ["play_clip", {}], ["output", {}]],
			[[0, "fire", 1, "start"], [1, "fire", 2, "clock"], [2, out_pin, 3, "next"], [3, "picked", 4, "play"], [3, "clip", 4, "clip"], [4, "audio", 5, "audio"]])
		check("euclidean graph compiles", g.compile(), str(g.get_diagnostics()))
		var on := _onsets(g.render_voice({}, int(rate * 1.0)))
		var hop := ms_frames(50.0)
		var steps := on.map(func(o: int) -> int: return roundi(float(o) / hop))
		var want := [0, 3, 6, 8, 11, 14] if out_pin == "trigger" else [0, 8]
		check("Euclidean %s fires on steps %s" % [out_pin, str(want)], steps == want, str(steps))
	var r := _make([["on_play", {}], ["trigger_repeat", {"interval": 50.0, "count": 8}], ["euclidean", {"pulses": 3, "steps": 8, "rotation": 1}],
		["clip_sequence", {"clips": [BLIP]}], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "fire", 2, "clock"], [2, "accent", 3, "next"], [3, "picked", 4, "play"], [3, "clip", 4, "clip"], [4, "audio", 5, "audio"]])
	r.compile()
	var ro := _onsets(r.render_voice({}, int(rate * 0.5)))
	check("Accent is the first pulse of the rotated cycle", ro.size() == 1 and roundi(float(ro[0]) / ms_frames(50.0)) == 2, str(ro))


# --- editor -----------------------------------------------------------------

