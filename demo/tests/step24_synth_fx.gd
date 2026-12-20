extends WGTest
## v1 nodes: synthesis (Oscillator, Wavetable, LFO, ADSR, Envelope Follower)
## and the effects rack (Compressor, Gate, Chorus, Flanger, Phaser, Tremolo,
## Ring Mod, Bitcrusher, Pitch Shift, Stereo Width, Filter band-pass and
## notch, brown Noise). Each is checked for what it should do to a signal,
## for ending cleanly, and for cost.

const TABLE := "res://tests/fixtures/table_sine_square.wav"
var rate := 44100.0
var perf := {}


func _ready() -> void:
	test_name = "STEP24"
	rate = AudioServer.get_mix_rate()
	_oscillator()
	_wavetable()
	_lfo_adsr_follower()
	_dynamics()
	_modulation()
	_character()
	_filters()
	print("STEP24 BASELINE cost per second of audio (one voice): ", ", ".join(perf.keys().map(func(k: String) -> String: return "%s %.0f us" % [k, perf[k]])))
	check_time("every v1 node costs under 1% of a core per voice", perf.values().max(), 10000.0, str(perf))
	finish()


## nodes: [type, props]; wires: [from, pin, to, pin]. Node 0 is On Play.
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
	return g


## An oscillator through `effect` (with props) to the Output, stopped after `seconds`.
func _through(effect: String, props: Dictionary, osc := {"frequency": 440.0, "level": 0.5}, seconds := 0.6) -> WaveGraph:
	var nodes := [["on_play", {}], ["oscillator", osc], ["trigger_delay", {"time": seconds * 1000.0}], [effect, props], ["output", {}]]
	var g := _make(nodes, [[0, "fire", 1, "play"], [0, "fire", 2, "trigger"], [2, "fire", 1, "stop"], [1, "audio", 3, "audio"], [3, "audio", 4, "audio"]])
	check("%s compiles" % effect, g.compile(), str(g.get_diagnostics()))
	return g


## Best of three renders (render_voice is deterministic), so one preempted run doesn't count.
func _timed(name: String, g: WaveGraph, frames: int) -> PackedVector2Array:
	var out := PackedVector2Array()
	for i in 3:
		var t0 := Time.get_ticks_usec()
		out = g.render_voice({}, frames)
		var us := float(Time.get_ticks_usec() - t0) / (float(maxi(out.size(), 1)) / rate)
		perf[name] = minf(perf.get(name, INF), us)
	return out


static func _peak(f: PackedVector2Array, from := 0, to := -1) -> float:
	var p := 0.0
	for i in range(from, f.size() if to < 0 else mini(to, f.size())):
		p = maxf(p, maxf(absf(f[i].x), absf(f[i].y)))
	return p


static func _rms(f: PackedVector2Array, from: int, to: int, ch := 0) -> float:
	var s := 0.0
	for i in range(from, to):
		s += f[i][ch] * f[i][ch]
	return sqrt(s / maxf(1.0, to - from))


func _freq(f: PackedVector2Array, from_s: float, to_s: float) -> float:
	return WGTest.measure_frequency(f, 0, int(from_s * rate), int(to_s * rate), rate)


func _oscillator() -> void:
	for wave in ["sine", "saw", "square", "triangle"]:
		var g := _make([["on_play", {}], ["oscillator", {"wave": wave, "frequency": 440.0, "level": 0.5}], ["output", {}]],
			[[0, "fire", 1, "play"], [1, "audio", 2, "audio"]])
		var f := g.render_voice({}, int(rate * 0.3))
		var hz := _freq(f, 0.05, 0.3)
		check("%s oscillator plays 440 Hz" % wave, absf(hz - 440.0) < 4.4, "%.1f Hz" % hz)
		check("%s stays near its level" % wave, _peak(f) > 0.4 and _peak(f) < 0.62, "peak %.3f" % _peak(f))
	# Band-limited saw: no full-height jump at the reset.
	var saw := _make([["on_play", {}], ["oscillator", {"wave": "saw", "frequency": 4000.0, "level": 0.5}], ["output", {}]], [[0, "fire", 1, "play"], [1, "audio", 2, "audio"]])
	var sf := saw.render_voice({}, int(rate * 0.1))
	var jump := 0.0
	for i in range(1000, sf.size()):
		jump = maxf(jump, absf(sf[i].x - sf[i - 1].x))
	check("the saw is band-limited (softened reset)", jump < 0.85, "largest step %.3f (naive: 1.0)" % jump)
	# Stop fades out and ends the voice.
	var g := _through("width", {}, {"frequency": 440.0, "level": 0.5}, 0.3)
	var f := _timed("oscillator", g, int(rate * 2.0))
	check("Stop ends an oscillator voice", f.size() > int(rate * 0.3) and f.size() < int(rate * 0.32), "%d frames" % f.size())
	check("without a click", _peak(f, f.size() - 8) < 0.05, "last %.3f" % _peak(f, f.size() - 8))
	# FM: a 5 Hz modulator, 60 Hz deep: vibrato.
	var fm := _make([["on_play", {}], ["oscillator", {"frequency": 5.0, "level": 1.0}], ["oscillator", {"frequency": 440.0, "level": 0.5, "fm_depth": 60.0}], ["output", {}]],
		[[0, "fire", 1, "play"], [0, "fire", 2, "play"], [1, "audio", 2, "fm"], [2, "audio", 3, "audio"]])
	var ff := fm.render_voice({}, int(rate * 0.5))
	var lo := INF
	var hi := 0.0
	for k in 8:
		var hz := _freq(ff, 0.02 + k * 0.05, 0.07 + k * 0.05)
		lo = minf(lo, hz)
		hi = maxf(hi, hz)
	check("FM bends the pitch", hi - lo > 50.0 and hi - lo < 160.0, "%.0f..%.0f Hz" % [lo, hi])


func _wavetable() -> void:
	for pos in [0.0, 1.0]:
		var g := _make([["on_play", {}], ["clip_sequence", {"clips": [TABLE]}], ["wavetable", {"frequency": 220.0, "position": pos, "level": 1.0}], ["output", {}]],
			[[0, "fire", 1, "next"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
		check("wavetable compiles", g.compile(), str(g.get_diagnostics()))
		var f := _timed("wavetable", g, int(rate * 0.4))
		var hz := _freq(f, 0.05, 0.4)
		check("wavetable plays its cycle at 220 Hz (position %.0f)" % pos, absf(hz - 220.0) < 3.0, "%.1f Hz" % hz)
		var crest := _peak(f, int(rate * 0.05)) / maxf(_rms(f, int(rate * 0.05), f.size()), 1e-6)
		if pos == 0.0:
			check("position 0 is the sine", absf(crest - 1.414) < 0.12, "crest %.2f" % crest)
		else:
			# The table plays band-limited (mip levels), so the square carries
			# its Gibbs overshoot (crest about 1.18; a sine is 1.41).
			check("position 1 is the square", crest < 1.25, "crest %.2f" % crest)


func _lfo_adsr_follower() -> void:
	# LFO on a Gain: the level wobbles at 4 Hz.
	var g := _make([["on_play", {}], ["oscillator", {"frequency": 440.0, "level": 0.5}], ["lfo", {"rate": 4.0, "depth": 0.5, "offset": 0.5}], ["gain", {}], ["output", {}]],
		[[0, "fire", 1, "play"], [1, "audio", 3, "audio"], [2, "value", 3, "gain"], [3, "audio", 4, "audio"]])
	var f := _timed("lfo", g, int(rate * 0.5))
	var levels := []
	for k in 10:
		levels.append(_rms(f, int(k * rate * 0.025), int((k + 1) * rate * 0.025)))
	check("an LFO moves a level", levels.max() > 0.25 and levels.min() < 0.08, str(levels.map(func(x: float) -> String: return "%.2f" % x)))
	# ADSR: attack, sustain level, release after Release, then the voice ends.
	var a := _make([["on_play", {}], ["oscillator", {"frequency": 440.0, "level": 1.0}], ["adsr", {"attack": 10.0, "decay": 50.0, "sustain": 0.5, "release": 100.0}],
			["gain", {}], ["trigger_delay", {"time": 300.0}], ["output", {}]],
		[[0, "fire", 1, "play"], [0, "fire", 2, "gate"], [0, "fire", 4, "trigger"], [4, "fire", 2, "release_now"], [2, "ended", 1, "stop"], [1, "audio", 3, "audio"], [2, "value", 3, "gain"], [3, "audio", 5, "audio"]])
	var af := _timed("adsr", a, int(rate * 2.0))
	var sustain := _peak(af, int(rate * 0.15), int(rate * 0.28))
	check("ADSR holds the sustain level", absf(sustain - 0.5) < 0.05, "%.3f" % sustain)
	check("and the voice ends after the release", af.size() > int(rate * 0.39) and af.size() < int(rate * 0.43), "%.3f s" % (af.size() / rate))
	# Follower: one oscillator's level drives another's gain.
	var fo := _make([["on_play", {}], ["oscillator", {"frequency": 440.0, "level": 0.5}], ["follower", {}], ["oscillator", {"frequency": 660.0, "level": 1.0}], ["gain", {}], ["output", {}]],
		[[0, "fire", 1, "play"], [0, "fire", 3, "play"], [1, "audio", 2, "audio"], [2, "level", 4, "gain"], [3, "audio", 4, "audio"], [4, "audio", 5, "audio"]])
	var fof := _timed("follower", fo, int(rate * 0.5))
	var p := _peak(fof, int(rate * 0.3))
	check("an envelope follower reads a level", absf(p - 0.5) < 0.06, "%.3f" % p)


func _dynamics() -> void:
	var c := _through("compressor", {"threshold": -20.0, "ratio": 10.0, "attack": 1.0, "release": 50.0}, {"frequency": 440.0, "level": 1.0}, 0.6)
	var cf := _timed("compressor", c, int(rate * 1.0))
	var out_db := linear_to_db(_peak(cf, int(rate * 0.3), int(rate * 0.55)))
	check("a compressor pulls 0 dB down to about -18 dB (10:1 over -20)", out_db > -19.5 and out_db < -16.0, "%.1f dB" % out_db)
	var quiet := _through("gate", {"threshold": -40.0}, {"frequency": 440.0, "level": 0.001}, 0.4)
	var qf := _timed("gate", quiet, int(rate * 1.0))
	check("a gate closes below the threshold", _peak(qf, int(rate * 0.2), int(rate * 0.35)) < 1e-5, "%.6f" % _peak(qf, int(rate * 0.2), int(rate * 0.35)))
	var loud := _through("gate", {"threshold": -40.0}, {"frequency": 440.0, "level": 0.5}, 0.4)
	check("and opens above it", _peak(loud.render_voice({}, int(rate)), int(rate * 0.1), int(rate * 0.3)) > 0.45)


func _modulation() -> void:
	for effect in ["chorus", "flanger", "phaser"]:
		var g := _through(effect, {}, {"frequency": 440.0, "level": 0.5}, 0.4)
		var f := _timed(effect, g, int(rate * 3.0))
		var dry := _through("width", {}, {"frequency": 440.0, "level": 0.5}, 0.4).render_voice({}, int(rate * 0.3))
		var diff := 0.0
		for i in range(int(rate * 0.1), int(rate * 0.3)):
			diff = maxf(diff, absf(f[i].x - dry[i].x))
		check("%s changes the sound" % effect, diff > 0.02, "max diff %.3f" % diff)
		check("%s stays bounded" % effect, _peak(f) < 1.2 and not is_nan(f[f.size() / 2].x), "peak %.3f" % _peak(f))
		check("%s rings out and ends" % effect, f.size() > int(rate * 0.4) and f.size() < int(rate * 0.75), "%.3f s" % (f.size() / rate))
	var t := _through("tremolo", {"rate": 4.0, "depth": 1.0}, {"frequency": 440.0, "level": 0.5}, 0.5)
	var tf := _timed("tremolo", t, int(rate))
	var lv := []
	for k in 10:
		lv.append(_rms(tf, int(k * rate * 0.025), int((k + 1) * rate * 0.025)))
	check("tremolo wobbles the level", lv.max() > 0.25 and lv.min() < 0.06, str(lv.map(func(x: float) -> String: return "%.2f" % x)))
	var pan := _through("tremolo", {"rate": 4.0, "depth": 1.0}, {"frequency": 440.0, "level": 0.5}, 0.5)
	pan.set_node_property(pan.get_node_ids()[3], "mode", "autopan")
	var pf := pan.render_voice({}, int(rate))
	var swing := 0.0
	for k in 8:
		var a := int(k * rate * 0.03)
		swing = maxf(swing, absf(_rms(pf, a, a + int(rate * 0.03), 0) - _rms(pf, a, a + int(rate * 0.03), 1)))
	check("autopan moves the sound between sides", swing > 0.2, "%.2f" % swing)
	var r := _through("ring_mod", {"frequency": 100.0}, {"frequency": 440.0, "level": 0.5}, 0.4)
	var rf := _timed("ring_mod", r, int(rate))
	var hz := _freq(rf, 0.05, 0.35)
	check("ring mod replaces the tone with sidebands", absf(hz - 440.0) > 20.0 and _peak(rf) <= 0.51, "%.0f Hz, peak %.2f" % [hz, _peak(rf)])


func _character() -> void:
	var b := _through("bitcrusher", {"bits": 2.0, "rate": rate}, {"frequency": 440.0, "level": 0.9}, 0.3)
	var bf := _timed("bitcrusher", b, int(rate))
	var values := {}
	for i in range(int(rate * 0.05), int(rate * 0.25)):
		values[snappedf(bf[i].x, 0.001)] = true
	check("a 2-bit crush leaves a few levels", values.size() <= 5, str(values.keys()))
	var ps := _through("pitch_shift", {"pitch": 12.0}, {"frequency": 220.0, "level": 0.5}, 0.6)
	var psf := _timed("pitch_shift", ps, int(rate * 2.0))
	var hz := _freq(psf, 0.15, 0.55)
	check("pitch shift +12 doubles the frequency", absf(hz - 440.0) < 22.0, "%.1f Hz" % hz)
	var w := _make([["on_play", {}], ["oscillator", {"frequency": 440.0, "level": 0.5}], ["pan", {"pan": -1.0}], ["width", {"width": 0.0}], ["output", {}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, "audio", 3, "audio"], [3, "audio", 4, "audio"]])
	var wf := _timed("width", w, int(rate * 0.2))
	var mono := true
	for i in range(100, wf.size()):
		if absf(wf[i].x - wf[i].y) > 1e-6:
			mono = false
			break
	check("width 0 makes a hard-left sound mono", mono and _peak(wf) > 0.1)
	var n := _make([["on_play", {}], ["noise", {"color": "brown"}], ["output", {}]], [[0, "fire", 1, "start"], [1, "audio", 2, "audio"]])
	var nf := _timed("noise (brown)", n, int(rate * 0.5))
	check("brown noise plays and stays bounded", _peak(nf) > 0.05 and _peak(nf) < 1.5, "%.3f" % _peak(nf))


func _filters() -> void:
	var band := func(hz: float, mode: String, cutoff: float) -> float:
		var g := _through("filter", {"mode": mode, "cutoff": cutoff, "resonance": 2.0}, {"frequency": hz, "level": 0.5}, 0.5)
		var f := g.render_voice({}, int(rate * 0.4))
		return linear_to_db(_rms(f, int(rate * 0.1), int(rate * 0.4)) / (0.5 / sqrt(2.0)))
	var pass_db: float = band.call(1000.0, "bandpass", 1000.0)
	var stop_db: float = band.call(100.0, "bandpass", 1000.0)
	check("band-pass keeps its center", pass_db > -1.5, "%.1f dB" % pass_db)
	check("band-pass cuts far below it", stop_db < -18.0, "%.1f dB" % stop_db)
	var notch_db: float = band.call(440.0, "notch", 440.0)
	var keep_db: float = band.call(2000.0, "notch", 440.0)
	check("notch removes its frequency", notch_db < -20.0, "%.1f dB" % notch_db)
	check("and keeps others", keep_db > -1.5, "%.1f dB" % keep_db)
