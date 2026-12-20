extends WGTest
## WaveGraph Pro 1.1 nodes: Vocoder, Formant Filter, Engine Model, Weather,
## Markov Melody. Runs when addons/wavegraph_pro 1.1 or later is installed in
## this project; passes with a note when Pro is missing or older.

const LOOP_A := "res://tests/fixtures/tone_concrete_500hz.wav"
const LOOP_B := "res://tests/fixtures/tone_gravel_300hz.wav"
var rate := 44100.0


func _ready() -> void:
	test_name = "STEP25-PRO11"
	rate = AudioServer.get_mix_rate()
	var pro := WaveGraph.get_node_packs().filter(func(p: Dictionary) -> bool: return p.name == "WaveGraph Pro")
	if pro.is_empty():
		check("Pro isn't installed: nothing to test", true)
		finish()
		return
	if String(pro[0].version).begins_with("1.0"):
		check("Pro %s is installed: the 1.1 nodes aren't there to test" % pro[0].version, true)
		finish()
		return
	check("the Pro pack has its 1.1 nodes (8 or more)", pro[0].nodes >= 8, str(pro))
	var ids := {}
	for e: Dictionary in WaveGraph.get_node_catalog():
		ids[e.id] = e
	var all := ["pro_vocoder", "pro_formant", "pro_engine", "pro_weather", "pro_markov"].all(func(id: String) -> bool: return ids.has(id) and ids[id].pack == "WaveGraph Pro" and String(ids[id].description) != "")
	check("the 1.1 nodes are in the catalog with descriptions", all)
	if ids.has("pro_engine"):
		check("the engine lists its 12 clip properties", Array(ids.pro_engine.clip_properties).size() == 12 and ids.pro_engine.clip_properties[0] == "clip_0" and ids.pro_engine.clip_properties[6] == "off_0", str(ids.pro_engine.clip_properties))
	_vocoder()
	_formant()
	_engine()
	_weather()
	_markov()
	finish()


func _graph(nodes: Array, wires: Array, seed := 0) -> WaveGraph:
	var g := WaveGraph.new()
	if seed != 0:
		g.random_seed = seed
	var list := []
	for n in nodes:
		var id := g.add_node(n[0], Vector2.ZERO)
		for k in n[1]:
			g.set_node_property(id, k, n[1][k])
		list.append(id)
	for w in wires:
		var err := g.connect_pins(list[w[0]], w[1], list[w[2]], w[3])
		assert(err == "", "%s: %s" % [w, err])
	return g


func _rms(f: PackedVector2Array, from: int, to: int) -> float:
	var s := 0.0
	to = mini(to, f.size())
	for i in range(from, to):
		s += f[i].x * f[i].x + f[i].y * f[i].y
	return sqrt(s / maxf(1.0, 2.0 * (to - from)))


# Goertzel magnitude of the left channel at hz.
func _level_at(f: PackedVector2Array, hz: float, from: int, to: int) -> float:
	var c := 2.0 * cos(TAU * hz / rate)
	var s1 := 0.0
	var s2 := 0.0
	for i in range(from, to):
		var s0 := f[i].x + c * s1 - s2
		s2 = s1
		s1 = s0
	return sqrt(maxf(0.0, s1 * s1 + s2 * s2 - c * s1 * s2)) / float(to - from)


func _db(a: float, b: float) -> float:
	return linear_to_db(maxf(a, 1e-9) / maxf(b, 1e-9))


# --- Vocoder: noise carrier, sine modulator. The output is noise narrowed to
# the band the modulator is in, so it crosses zero at about the sine's rate.
func _vocode(mod_hz: float, props: Dictionary, connect_mod := true) -> PackedVector2Array:
	var wires := [[0, "fire", 1, "start"], [0, "fire", 2, "play"], [1, "audio", 3, "carrier"], [3, "audio", 4, "audio"]]
	if connect_mod:
		wires.append([2, "audio", 3, "modulator"])
	var g := _graph([["on_play", {}], ["noise", {"level": 0.5}], ["oscillator", {"frequency": mod_hz, "level": 0.5}], ["pro_vocoder", props], ["output", {}]], wires, 11)
	return g.render_voice({}, int(rate * 0.6))


func _vocoder() -> void:
	for hz in [400.0, 2000.0]:
		var f := _vocode(hz, {})
		var got := WGTest.measure_frequency(f, 0, int(rate * 0.1), f.size(), rate)
		check("vocoder: the noise takes the modulator's band (%d Hz)" % hz, absf(got - hz) < hz * 0.2, "%.0f Hz" % got)
	var s := _vocode(500.0, {"shift": 12.0})
	var sh := WGTest.measure_frequency(s, 0, int(rate * 0.1), s.size(), rate)
	check("vocoder: formant shift +12 moves the band an octave up", absf(sh - 1000.0) < 250.0, "%.0f Hz" % sh)
	for bands in [16, 32]:
		var lv := _vocode(1000.0, {"bands": bands})
		var level := _db(_rms(lv, int(rate * 0.1), lv.size()), 0.5 / sqrt(2.0))
		check("vocoder: %d bands come out near the modulator's level" % bands, level > -8.0 and level < 6.0, "%.1f dB" % level)
		print("STEP25 BASELINE vocoder %d bands, level vs modulator %.1f dB" % [bands, level])
	var q := _vocode(1000.0, {}, false)
	check("vocoder: silent without a modulator", WGTest.peak(q) < 1e-4, "%f" % WGTest.peak(q))
	var dry := _vocode(1000.0, {"mix": 0.0})
	check("vocoder: Mix 0 is the dry modulator", absf(_db(_rms(dry, int(rate * 0.1), dry.size()), 0.5 / sqrt(2.0))) < 0.5)


# --- Formant: a 50 Hz saw has harmonics at 250 and 600 Hz, the first
# formants of "i" and "a".
func _formant_render(vowel: float) -> PackedVector2Array:
	var g := _graph([["on_play", {}], ["oscillator", {"wave": "saw", "frequency": 50.0, "level": 0.5}], ["pro_formant", {"vowel": vowel}], ["output", {}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, "audio", 3, "audio"]])
	return g.render_voice({}, int(rate * 0.5))


func _formant() -> void:
	var a := _formant_render(0.0)
	var i := _formant_render(2.0)
	var from := int(rate * 0.1)
	var a_ratio := _db(_level_at(a, 600.0, from, a.size()), _level_at(a, 250.0, from, a.size()))
	var i_ratio := _db(_level_at(i, 250.0, from, i.size()), _level_at(i, 600.0, from, i.size()))
	check("formant: \"a\" brings out 600 Hz over 250 Hz", a_ratio > 6.0, "%.1f dB" % a_ratio)
	check("formant: \"i\" brings out 250 Hz over 600 Hz", i_ratio > 6.0, "%.1f dB" % i_ratio)
	var level := _db(_rms(a, from, a.size()), 0.5 / sqrt(3.0))
	check("formant: the vowel stays near the input's level", level > -15.0 and level < 6.0, "%.1f dB" % level)
	print("STEP25 BASELINE formant level vs saw %.1f dB" % level)


# --- Engine: loop A (500 Hz) at 1000 RPM, loop B (300 Hz) at 2000 RPM.
func _engine_render(rpm: float, load := 1.0, stop_ms := 0.0) -> PackedVector2Array:
	var nodes := [["on_play", {}], ["pro_engine", {"clip_0": LOOP_A, "rpm_0": 1000.0, "clip_1": LOOP_B, "rpm_1": 2000.0, "rpm": rpm, "load": load}], ["output", {}]]
	var wires := [[0, "fire", 1, "play"], [1, "audio", 2, "audio"]]
	if stop_ms > 0.0:
		nodes.append(["trigger_delay", {"time": stop_ms}])
		wires.append([0, "fire", 3, "trigger"])
		wires.append([3, "fire", 1, "stop"])
	var g := _graph(nodes, wires)
	if stop_ms == 0.0:
		check_compiled(g)
	return g.render_voice({}, int(rate * 0.6))


var _engine_compiled := false
func check_compiled(g: WaveGraph) -> void:
	if _engine_compiled:
		return
	_engine_compiled = true
	check("engine: a graph with loops compiles", g.compile(), str(g.get_diagnostics()))
	check("engine: its loops count as dependencies for export", Array(g.get_clip_paths()).has(LOOP_A) and Array(g.get_clip_paths()).has(LOOP_B), str(g.get_clip_paths()))


func _engine() -> void:
	var from := int(rate * 0.15)
	for c in [[1000.0, 500.0], [2000.0, 300.0], [500.0, 250.0], [4000.0, 600.0]]:
		var f := _engine_render(c[0])
		var hz := WGTest.measure_frequency(f, 0, from, f.size(), rate)
		check("engine: %d RPM plays at %d Hz" % [c[0], c[1]], absf(hz - c[1]) < c[1] * 0.03, "%.1f Hz" % hz)
	var ra := _rms(_engine_render(1000.0), from, int(rate * 0.6))
	var rb := _rms(_engine_render(2000.0), from, int(rate * 0.6))
	var rm := _rms(_engine_render(1500.0), from, int(rate * 0.6))
	var eq := _db(rm, sqrt((ra * ra + rb * rb) * 0.5))
	check("engine: the crossfade halfway is equal-power", absf(eq) < 1.5, "%.2f dB" % eq)
	var off := _db(_rms(_engine_render(1000.0, 0.0), from, int(rate * 0.6)), ra)
	check("engine: off-load (no off clips) is quieter", off < -3.0 and off > -20.0, "%.1f dB" % off)
	var s := _engine_render(1000.0, 1.0, 200.0)
	check("engine: Stop fades out and ends the voice", s.size() > int(rate * 0.2) and s.size() < int(rate * 0.4), "%.3f s" % (s.size() / rate))


# --- Weather
func _weather_render(mode: String, props: Dictionary, seed := 77) -> PackedVector2Array:
	var p := props.duplicate()
	p["mode"] = mode
	var g := _graph([["on_play", {}], ["pro_weather", p], ["trigger_delay", {"time": 1000.0}], ["output", {}]],
		[[0, "fire", 1, "play"], [0, "fire", 2, "trigger"], [2, "fire", 1, "stop"], [1, "audio", 3, "audio"]], seed)
	return g.render_voice({}, int(rate * 2.5))


func _weather() -> void:
	for mode in ["rain", "wind", "fire"]:
		var f := _weather_render(mode, {"intensity": 0.6})
		var r := _rms(f, int(rate * 0.2), int(rate * 1.0))
		check("weather %s: makes sound without clipping" % mode, r > 0.005 and WGTest.peak(f) < 1.0, "rms %.4f peak %.2f" % [r, WGTest.peak(f)])
		check("weather %s: the same seed renders the same" % mode, f == _weather_render(mode, {"intensity": 0.6}))
		check("weather %s: Stop fades it out and ends the voice" % mode, f.size() > int(rate * 1.0) and f.size() < int(rate * 1.6), "%.3f s" % (f.size() / rate))
		var lo := _rms(_weather_render(mode, {"intensity": 0.1}), int(rate * 0.2), int(rate * 1.0))
		var hi := _rms(_weather_render(mode, {"intensity": 0.9}), int(rate * 0.2), int(rate * 1.0))
		check("weather %s: more intensity is louder" % mode, _db(hi, lo) > 3.0, "%.1f dB" % _db(hi, lo))
		print("STEP25 BASELINE weather %s rms %.3f (0.6), %.3f (0.1), %.3f (0.9)" % [mode, r, lo, hi])
	var dull := _weather_render("rain", {"brightness": 0.0})
	var bright := _weather_render("rain", {"brightness": 1.0})
	var zd := WGTest.measure_frequency(dull, 0, int(rate * 0.2), int(rate * 1.0), rate)
	var zb := WGTest.measure_frequency(bright, 0, int(rate * 0.2), int(rate * 1.0), rate)
	check("weather rain: a brighter surface sounds brighter", zb > zd * 1.3, "%.0f vs %.0f crossings/s" % [zb, zd])


# --- Markov: a Step every 100 ms drives an oscillator through Frequency.
func _markov_notes(props: Dictionary, steps := 12, seed := 5) -> Array:
	var g := _graph([["on_play", {}], ["trigger_repeat", {"interval": 100.0, "count": float(steps)}], ["pro_markov", props], ["oscillator", {"level": 0.5}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "fire", 2, "step"], [2, "note", 3, "play"], [2, "frequency", 3, "frequency"], [3, "audio", 4, "audio"]], seed)
	var f := g.render_voice({}, int(rate * 0.1 * steps))
	var out := []
	for n in steps:
		var a := int(rate * (0.1 * n + 0.02))
		var b := mini(int(rate * (0.1 * n + 0.095)), f.size())
		out.append(_frequency(f, a, b))
	return out


# Frequency from the first to the last rising zero crossing, interpolated
# between samples: precise to well under a cent over 75 ms.
func _frequency(f: PackedVector2Array, from: int, to: int) -> float:
	var first := -1.0
	var last := -1.0
	var count := 0
	for i in range(from + 1, mini(to, f.size())):
		var a: float = f[i - 1].x
		var b: float = f[i].x
		if a <= 0.0 and b > 0.0:
			var t := float(i - 1) + a / (a - b)
			if first < 0.0:
				first = t
			last = t
			count += 1
	return (count - 1) * rate / (last - first) if count > 1 else 0.0


func _nearest_midi(hz: float) -> float:
	return 69.0 + 12.0 * log(maxf(hz, 1.0) / 440.0) / log(2.0)


func _markov() -> void:
	var notes := _markov_notes({})
	var major := [0, 2, 4, 5, 7, 9, 11, 12]
	var in_scale := true
	var distinct := {}
	for hz: float in notes:
		var m := _nearest_midi(hz)
		in_scale = in_scale and absf(m - roundf(m)) < 0.1 and major.has(int(roundf(m)) - 60)
		distinct[int(roundf(m))] = true
	check("markov: every note is in C major, C4 to C5", in_scale, str(notes))
	check("markov: and it moves around", distinct.size() >= 4, str(distinct.keys()))
	check("markov: the same seed plays the same melody", notes == _markov_notes({}))
	check("markov: another seed plays another", notes != _markov_notes({}, 12, 6))
	var cycle := _markov_notes({"root": 69, "matrix": "[[0, 1, 0], [0, 0, 1], [1, 0, 0]]"}, 6)
	var want := [440.0, 493.88, 554.37, 440.0, 493.88, 554.37]
	var ok := true
	for k in want.size():
		ok = ok and absf(cycle[k] - want[k]) < want[k] * 0.005
	check("markov: a custom matrix is followed exactly (A B C# A B C#)", ok, str(cycle))
	var penta := _markov_notes({"scale": "pentatonic", "octaves": 2}, 16)
	var ok_p := true
	for hz: float in penta:
		ok_p = ok_p and [0, 2, 4, 7, 9].has(posmod(int(roundf(_nearest_midi(hz))) - 60, 12))
	check("markov: pentatonic over two octaves stays in the scale", ok_p, str(penta))
