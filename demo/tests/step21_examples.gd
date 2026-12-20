extends WGTest
## Phase 2, step 21: the five examples pass their acceptance tests.

var rate := 44100.0


func _ready() -> void:
	test_name = "STEP21"
	rate = AudioServer.get_mix_rate()
	await _footsteps()
	_weapon()
	_engine()
	_ambience()
	await _ui()
	await wait_seconds(0.3)
	finish()


func _load(path: String) -> WaveGraph:
	var g: WaveGraph = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE)
	check("%s compiles" % path.get_file(), g != null and g.compile(), str(g.get_diagnostics()) if g else "missing")
	return g


## Footsteps: overlapping steps keep their surface; picks avoid immediate repeats.
func _footsteps() -> void:
	var g := _load("res://footsteps.wavegraph")
	g.random_seed = 77
	var p := AudioStreamPlayer.new()
	p.stream = g
	p.max_polyphony = 8
	p.volume_db = -40
	add_child(p)
	for i in 24:
		p.set("parameters/surface", [0, 0, 1, 0, 1, 1][i % 6])
		p.set("parameters/speed", 0.5)
		p.play()
		# Past one audio buffer, so each voice makes its pick before the next
		# starts (voices that start in the same block are mixed newest first).
		await wait_seconds(0.03)
	await wait_seconds(0.2)
	var trace: Array = g.get_voice_trace()
	var kept := trace.all(func(v: Dictionary) -> bool:
		return String(v.clip).contains("gravel" if int(v.inputs_start.surface) == 0 else "concrete"))
	check("footsteps keep their surface across overlapping plays", kept and trace.size() == 24)
	# Voices pick when they're first mixed, which isn't always play order:
	# check repeats in the order the picks were made.
	var by_pick := trace.duplicate()
	by_pick.sort_custom(func(a: Dictionary, b: Dictionary) -> bool: return a.pick_order < b.pick_order)
	var repeats := 0
	for surface in [0, 1]:
		var picks := by_pick.filter(func(v: Dictionary) -> bool: return int(v.inputs_start.surface) == surface).map(func(v: Dictionary) -> String: return v.clip)
		for i in range(1, picks.size()):
			repeats += int(picks[i] == picks[i - 1])
	check("and never repeat a clip back to back", repeats == 0, "%d repeats" % repeats)
	p.stop()


## Weapon: layers keep their timing across block boundaries; the voice ends after the tail.
func _weapon() -> void:
	var renders := []
	for size in [64, 128, 256]:
		var g := _load("res://examples/weapon/weapon.wavegraph")
		g.random_seed = 5
		g.block_size = size
		g.compile()
		g.reset_random()
		renders.append(g.render_voice({"distance": 0.3}, int(3 * rate)))
	check("weapon renders identically at block sizes 64, 128 and 256", renders[0] == renders[1] and renders[1] == renders[2], "%d / %d / %d frames" % [renders[0].size(), renders[1].size(), renders[2].size()])
	# The tail layer (1.1 s echo recordings, unpitched) starts 40 ms in and ends last.
	var tail_frames := int(round(1.1 * rate))
	var expected := int(round(0.04 * rate)) + tail_frames
	# Godot's resampler trims a few frames converting the 48 kHz tail.
	check("the voice ends right after the tail layer", absi(renders[0].size() - expected) <= 6, "%d frames, expected %d" % [renders[0].size(), expected])
	var near := _load("res://examples/weapon/weapon.wavegraph")
	near.random_seed = 5
	near.reset_random()
	var far := near.duplicate()
	var a := near.render_voice({"distance": 0.0}, int(rate))
	near.reset_random()
	var b := near.render_voice({"distance": 1.0}, int(rate))
	check("distance softens the crack", WGTest.peak(b.slice(0, int(0.01 * rate))) < WGTest.peak(a.slice(0, int(0.01 * rate))) * 0.7)


## Engine: follows changing RPM without retriggering or clicking.
func _engine() -> void:
	var g := _load("res://examples/engine/engine.wavegraph")
	var changes := []
	for k in 13:
		changes.append({"frame": int((0.5 + k * 0.25) * rate), "input": "rpm", "value": 0.1 + 0.8 * k / 12.0})
	var sweep := g.render_voice({"rpm": 0.1}, int(4.5 * rate), changes)
	check("the engine runs continuously", sweep.size() == int(4.5 * rate), "%d frames" % sweep.size())
	# A click would be steeper than anything the engine does at a steady RPM.
	var steady_max := 0.0
	for k in 9:
		steady_max = maxf(steady_max, _max_step(g.render_voice({"rpm": 0.1 + 0.1 * k}, int(1.5 * rate))))
	check("no clicks while RPM moves", _max_step(sweep) <= steady_max * 1.1, "largest step %.4f (steady RPMs up to %.4f)" % [_max_step(sweep), steady_max])
	var low := _fundamental(sweep, int(0.2 * rate))
	var high := _fundamental(sweep, int(4.2 * rate))
	check("pitch rises with RPM", high > low * 1.8, "%.0f Hz → %.0f Hz" % [low, high])


## Ambience: loops continuously and transitions between two states.
func _ambience() -> void:
	var g := _load("res://examples/ambience/ambience.wavegraph")
	var at := int(6.0 * rate)
	var out := g.render_voice({"place": 0}, int(14 * rate), [{"frame": at, "input": "place", "value": 1}])
	check("the ambience keeps playing past its loops' length", out.size() == int(14 * rate))
	var gaps := 0
	for k in range(0, out.size() - int(0.25 * rate), int(0.25 * rate)):
		gaps += int(_rms(out, k, k + int(0.25 * rate)) < 0.01)
	check("with no silent gaps at loop seams", gaps == 0, "%d quiet windows" % gaps)
	var forest := _zcr(out, int(1 * rate), int(5.5 * rate))
	var cave := _zcr(out, int(9 * rate), int(13.5 * rate))
	check("switching place changes the environment", cave < forest * 0.7, "%.0f → %.0f crossings/s" % [forest, cave])
	var during := _rms(out, at + int(0.9 * rate), at + int(1.1 * rate))
	var before := _rms(out, at - int(1.0 * rate), at)
	check("the transition doesn't dip in level", during > before * 0.5, "rms %.3f during, %.3f before" % [during, before])


## UI: pitch varies within bounds; rapid duplicates are blocked.
func _ui() -> void:
	var g := _load("res://examples/ui/ui.wavegraph")
	var pitches := []
	for i in 40:
		g.render_voice({}, 4000)
		await wait_seconds(0.09) # past the 80 ms cooldown
		pitches.append(g.get_voice_trace().back().pitch_semitones)
	check("pitch varies within ±2 semitones", pitches.all(func(p: float) -> bool: return absf(p) <= 2.0) and pitches.max() - pitches.min() > 1.5, "range %.2f..%.2f" % [pitches.min(), pitches.max()])
	await wait_seconds(0.1)
	g.clear_voice_trace()
	var p := AudioStreamPlayer.new()
	p.stream = g
	p.max_polyphony = 8
	add_child(p)
	for i in 5:
		p.play()
	await wait_seconds(0.3)
	var heard: int = g.get_voice_trace().filter(func(v: Dictionary) -> bool: return v.peak > 0.01).size()
	check("five clicks in one frame make one sound", heard == 1, "%d audible of %d" % [heard, g.get_voice_trace().size()])
	p.play()
	await wait_seconds(0.2)
	check("a click after the cooldown plays", g.get_voice_trace().back().peak > 0.01)


func _max_step(f: PackedVector2Array) -> float:
	var m := 0.0
	for i in range(1, f.size()):
		m = maxf(m, absf(f[i].x - f[i - 1].x))
	return m


## Fundamental frequency, YIN-style: the first lag where the cumulative-mean
## normalized difference dips below a threshold (25-400 Hz).
func _fundamental(f: PackedVector2Array, at: int) -> float:
	var n := 2048
	var max_lag := int(rate / 25.0)
	var x := PackedFloat32Array()
	x.resize(n + max_lag)
	for i in x.size():
		x[i] = f[at + i].x
	var running := 0.0
	var prev := 1.0
	for lag in range(1, max_lag):
		var d := 0.0
		for i in range(0, n, 2):
			var e := x[i] - x[i + lag]
			d += e * e
		running += d
		var norm := d * lag / maxf(running, 1e-12)
		if lag >= int(rate / 400.0) and norm < 0.2 and norm < prev:
			# Walk to the bottom of this dip.
			var best := lag
			var best_norm := norm
			for k in range(lag + 1, mini(lag + 40, max_lag)):
				var dk := 0.0
				for i in range(0, n, 2):
					var e := x[i] - x[i + k]
					dk += e * e
				var nk := dk * k / maxf(running + dk, 1e-12)
				if nk < best_norm:
					best_norm = nk
					best = k
			return rate / best
		prev = norm
	return 0.0


func _zcr(f: PackedVector2Array, a: int, b: int) -> float:
	var n := 0
	for i in range(a + 1, b):
		n += int(signf(f[i].x) != signf(f[i - 1].x))
	return n * rate / float(b - a)


func _rms(f: PackedVector2Array, a: int, b: int) -> float:
	var s := 0.0
	for i in range(a, b):
		s += f[i].x * f[i].x
	return sqrt(s / maxf(b - a, 1))
