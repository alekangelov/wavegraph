extends Node
## Game-like runtime benchmark (not part of the test suite: the runner only
## picks up step*.tscn). Each scenario builds a scene of playbacks and mixes
## them offline in 512-frame callbacks, the way Godot's mixer calls _mix(),
## for SECONDS of audio. Cost is the CPU time spent inside the mix callbacks
## (WaveGraph.get_mix_stats(), which times every _mix() of WaveGraph and
## WaveGraphMusic), best of RUNS, in microseconds per second of audio.
## Run with a template_release build:
##   godot --headless --path demo res://tests/bench_runtime.tscn
## Optional: -- --only=a,b --seconds=N --runs=N
## Each line: "BENCHRT <scenario> scene_us=<per second> voice_us=<per voice> ..."
## and a "checksum" of the mixed output (sum of |samples|), which must not
## change between builds unless the sound changed.

const LOOP := "res://tests/fixtures/tone_loop_317hz.wav"
const HIT := "res://tests/fixtures/music/hit.wav"
const CLICK := "res://tests/fixtures/click_2ms.wav"
const GRAVEL := ["res://sounds/gravel_1.wav", "res://sounds/gravel_2.wav", "res://sounds/gravel_3.wav"]
const CONCRETE := ["res://sounds/concrete_1.wav", "res://sounds/concrete_2.wav", "res://sounds/concrete_3.wav"]
const STEMS := ["res://tests/fixtures/music/level_a.wav", "res://tests/fixtures/music/level_b.wav",
	"res://tests/fixtures/music/tone.wav", "res://tests/fixtures/music/tone_inverted.wav",
	"res://tests/fixtures/sine_stereo_44k.wav", "res://tests/fixtures/loud_1k_stereo_m23.wav"]
const CHUNK := 512

var seconds := 10.0
var runs := 5
var rate := 44100.0
var only := []
var dump := "" # --dump=DIR: write each scenario's summed output (raw float32 stereo) for before/after comparisons
var current := ""
var profile := false # --profile: per-node costs (the editor profiler) after each scenario's last run
var profiled := []


func _ready() -> void:
	get_tree().create_timer(3000.0).timeout.connect(func() -> void: get_tree().quit(1)) # watchdog
	rate = AudioServer.get_mix_rate()
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--only="):
			only = arg.get_slice("=", 1).split(",")
		elif arg.begins_with("--seconds="):
			seconds = float(arg.get_slice("=", 1))
		elif arg.begins_with("--dump="):
			dump = arg.get_slice("=", 1)
		elif arg == "--profile":
			profile = true
		elif arg.begins_with("--runs="):
			runs = int(arg.get_slice("=", 1))
	var scenarios := [
		["a_footsteps", 64], ["b_ambience", 32], ["c_weapons", 16], ["d_music", 9], ["e_worst", 8], ["f_starts", 0], ["g_idle", 64],
	]
	for s in scenarios:
		if not only.is_empty() and not (s[0].substr(0, 1) in only):
			continue
		var best := INF
		var best_main := INF
		var sum := 0.0
		var calls := 0
		current = s[0]
		for r in runs:
			var res: Dictionary = call("_run_" + s[0])
			if res.us < best:
				best = res.us
			best_main = minf(best_main, res.get("main_us", 0.0))
			sum = res.sum
			calls = res.calls
		for g in profiled:
			var costs: Dictionary = g.get_node_costs()
			for id in costs:
				print("PROFILE %s %s %.1f" % [s[0], g.get_node(id).type, costs[id]])
		profiled.clear()
		var voices: int = s[1] if s[1] > 0 else 1000
		var line := "BENCHRT %s scene_us=%.1f voice_us=%.2f checksum=%.4f calls=%d" % [s[0], best, best / voices, sum, calls]
		if best_main < INF and best_main > 0.0:
			line += " main_us=%.1f" % best_main
		print(line)
	print("BENCHRT done mix_rate %d seconds %.0f runs %d" % [rate, seconds, runs])
	get_tree().quit(0)


# --- helpers -----------------------------------------------------------------

func _graph(nodes: Array, wires: Array, seed := 7, inputs := []) -> WaveGraph:
	var g := WaveGraph.new()
	for i in inputs:
		g.add_input(i[0], i[1], "on_play")
		if i.size() > 2:
			g.set_input_property(i[0], "options", PackedStringArray(i[2]))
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


func _compile(g: WaveGraph) -> WaveGraph:
	if profile:
		g.set_inspect(true)
		profiled = [g]
	if not g.compile():
		push_error("bench graph failed to compile: %s" % str(g.get_diagnostics()))
	return g


## Mixes every playing playback for `seconds`; `events` is a callable(chunk_index)
## run before each callback round (fires, starts). Returns µs inside _mix per
## second of audio and a checksum of the output.
func _mix_scene(pbs: Array, events: Callable) -> Dictionary:
	var chunks := int(ceil(seconds * rate / CHUNK))
	var sum := 0.0
	var mix := PackedFloat32Array()
	if dump != "":
		mix.resize(chunks * CHUNK * 2)
	WaveGraph.reset_mix_stats()
	for c in chunks:
		events.call(c)
		for pb in pbs:
			if pb.is_playing():
				var out: PackedVector2Array = pb.mix_audio(1.0, CHUNK)
				if c % 16 == 0: # sample the output for the checksum (cheap)
					for f in range(0, out.size(), 7):
						sum += absf(out[f].x) + absf(out[f].y)
				if dump != "":
					var base := c * CHUNK * 2
					for f in out.size():
						mix[base + f * 2] += out[f].x
						mix[base + f * 2 + 1] += out[f].y
	var st := WaveGraph.get_mix_stats()
	if dump != "":
		DirAccess.make_dir_recursive_absolute(dump)
		var fa := FileAccess.open(dump.path_join(current + ".f32"), FileAccess.WRITE)
		fa.store_buffer(mix.to_byte_array())
		fa.close()
	var audio_s := chunks * CHUNK / rate
	return {"us": st.seconds_total * 1e6 / audio_s, "sum": sum, "calls": st.calls}


# --- a. footsteps: 64 held voices, step trigger at game rates -------------------

func _footstep_graph() -> WaveGraph:
	var g := _graph([
		["input", {"input": "step"}], ["input", {"input": "surface"}], ["random_clip", {"sets": [{"clips": GRAVEL}, {"clips": CONCRETE}], "no_repeat": 1}],
		["random", {"min": -1.0, "max": 1.0}], ["play_clip", {}], ["gain", {"gain": 0.8}], ["delay", {"time": 90.0, "mix": 0.3}],
		["output", {"hold": true}],
	], [
		[0, "value", 2, "pick"], [0, "value", 3, "trigger"], [1, "value", 2, "key"], [2, "clip", 4, "clip"], [2, "picked", 4, "play"],
		[3, "value", 4, "pitch"], [4, "audio", 5, "audio"], [5, "audio", 6, "audio"], [6, "audio", 7, "audio"],
	], 7, [["step", "trigger"], ["surface", "enum", ["Gravel", "Concrete"]]])
	return _compile(g)


func _run_a_footsteps() -> Dictionary:
	var g := _footstep_graph()
	var pbs := []
	var period := []
	for i in 64:
		var pb: WaveGraphPlayback = g.instantiate_playback()
		pb.start(0.0)
		pbs.append(pb)
		# Characters walk at different paces; many are slow (idle most of the time).
		period.append(int(rate * (0.5 + float(i % 8) * 0.25) / CHUNK))
	return _mix_scene(pbs, func(c: int) -> void:
		for i in 64:
			if (c + i * 3) % period[i] == 0:
				pbs[i].fire("step"))


# --- b. ambience emitters: 32 loops, world nodes, 75% virtual ------------------

func _run_b_ambience() -> Dictionary:
	var g := _graph([
		["on_play", {}], ["random_clip", {"sets": [{"clips": [LOOP]}]}], ["loop_clip", {}], ["spatial_info", {}],
		["curve", {}], ["filter", {"cutoff": 3000.0}], ["reverb", {"room": 0.7, "mix": 0.3}], ["math", {"op": "divide", "b": 90.0}],
		["pan", {}], ["output", {}],
	], [
		[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 5, "audio"],
		[5, "audio", 6, "audio"], [6, "audio", 8, "audio"], [3, "azimuth", 7, "a"], [7, "result", 8, "pan"], [8, "audio", 9, "audio"],
	])
	g.virtualize = true
	_compile(g)
	var pbs := []
	for i in 32:
		var pb: WaveGraphPlayback = g.instantiate_playback()
		pb.set_audibility(1.0 if i % 4 == 0 else 0.0001)
		pb.start(0.0)
		pbs.append(pb)
	return _mix_scene(pbs, func(_c: int) -> void: pass)


# --- c. weapons: 16 held graphs, big effect chains, mostly silent input ----------

func _run_c_weapons() -> Dictionary:
	var g := _graph([
		["input", {"input": "fire"}], ["random_clip", {"sets": [{"clips": [HIT, CLICK]}]}], ["play_clip", {}],
		["distortion", {"drive": 12.0}], ["filter", {"cutoff": 4000.0}], ["eq", {"low_freq": 200.0, "low_gain": 4.0}],
		["compressor", {"threshold": -18.0, "ratio": 4.0}], ["delay", {"time": 120.0, "feedback": 0.3, "mix": 0.25}],
		["reverb", {"room": 0.5, "mix": 0.2}], ["limiter", {"ceiling": -1.0}], ["output", {"hold": true}],
	], [
		[0, "value", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"], [3, "audio", 4, "audio"],
		[4, "audio", 5, "audio"], [5, "audio", 6, "audio"], [6, "audio", 7, "audio"], [7, "audio", 8, "audio"], [8, "audio", 9, "audio"],
		[9, "audio", 10, "audio"],
	], 7, [["fire", "trigger"]])
	_compile(g)
	var pbs := []
	var period := []
	for i in 16:
		var pb: WaveGraphPlayback = g.instantiate_playback()
		pb.start(0.0)
		pbs.append(pb)
		period.append(int(rate * (2.0 + float(i % 4) * 1.0) / CHUNK)) # a shot every 2-5 s
	return _mix_scene(pbs, func(c: int) -> void:
		for i in 16:
			if (c + i * 5) % period[i] == 0:
				pbs[i].fire("fire"))


# --- d. music: 6 stems + 8 SFX graphs on the music clock ------------------------

func _run_d_music() -> Dictionary:
	var m := WaveGraphMusic.new()
	m.random_seed = 3
	m.add_segment("loop", 4)
	m.set_segment_property("loop", "bpm", 120.0)
	for k in STEMS.size():
		m.add_stem("loop", "stem%d" % k, STEMS[k])
	m.add_state("play")
	m.add_to_playlist("play", "loop")
	if not m.compile():
		push_error("music failed to compile: %s" % str(m.get_diagnostics()))
	var g := _graph([
		["music_clock", {}], ["quantize", {"grid": "beat"}], ["random_clip", {"sets": [{"clips": [HIT]}]}], ["play_clip", {}],
		["gain", {"gain": 0.5}], ["output", {"hold": true}],
	], [
		[0, "bar", 1, "trigger"], [1, "fire", 2, "pick"], [2, "picked", 3, "play"], [2, "clip", 3, "clip"], [3, "audio", 4, "audio"],
		[4, "audio", 5, "audio"],
	])
	_compile(g)
	var mp: AudioStreamPlayback = m.instantiate_playback()
	mp.start(0.0)
	var pbs := [mp]
	for i in 8:
		var pb: WaveGraphPlayback = g.instantiate_playback()
		pb.start(0.0)
		pbs.append(pb)
	return _mix_scene(pbs, func(_c: int) -> void: pass)


# --- e. worst case: 8 voices, every effect busy -----------------------------------

func _run_e_worst() -> Dictionary:
	var fx := [
		["filter", {"cutoff": 3000.0}], ["eq", {"low_freq": 300.0, "low_gain": 3.0}], ["distortion", {"drive": 6.0}],
		["compressor", {"threshold": -20.0, "ratio": 4.0}], ["chorus", {}], ["phaser", {}], ["flanger", {}],
		["tremolo", {}], ["delay", {"time": 200.0, "feedback": 0.4, "mix": 0.3}], ["reverb", {"room": 0.6, "mix": 0.3}],
		["pan", {"pan": 0.2}], ["limiter", {"ceiling": -1.0}],
	]
	var nodes := [["on_play", {}], ["oscillator", {"wave": "saw", "frequency": 220.0, "level": 0.4}]]
	var wires := [[0, "fire", 1, "play"]]
	for k in fx.size():
		nodes.append(fx[k])
		wires.append([k + 1, "audio", k + 2, "audio"])
	nodes.append(["output", {}])
	wires.append([fx.size() + 1, "audio", fx.size() + 2, "audio"])
	var g := _compile(_graph(nodes, wires))
	var pbs := []
	for i in 8:
		var pb: WaveGraphPlayback = g.instantiate_playback()
		pb.start(0.0)
		pbs.append(pb)
	return _mix_scene(pbs, func(_c: int) -> void: pass)


# --- f. voice start cost: 1000 one-shot starts per second ----------------------------

func _run_f_starts() -> Dictionary:
	var g := _compile(_graph([
		["on_play", {}], ["random_clip", {"sets": [{"clips": [CLICK, HIT]}]}], ["play_clip", {}], ["gain", {"gain": 0.5}], ["output", {}],
	], [
		[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"], [3, "audio", 4, "audio"],
	]))
	var pbs := []
	var per_chunk := 1000.0 * CHUNK / rate
	var acc := [0.0]
	var main_us := [0]
	var res := _mix_scene(pbs, func(_c: int) -> void:
		var live := []
		for pb in pbs:
			if pb.is_playing():
				live.append(pb)
		pbs.clear()
		pbs.append_array(live)
		acc[0] += per_chunk
		var t0 := Time.get_ticks_usec()
		while acc[0] >= 1.0:
			acc[0] -= 1.0
			var pb: WaveGraphPlayback = g.instantiate_playback()
			pb.start(0.0)
			pbs.append(pb)
		main_us[0] += Time.get_ticks_usec() - t0)
	res["main_us"] = float(main_us[0]) / seconds # main-thread µs per second (instantiate + start, GDScript calls included)
	return res


# --- g. idle floor: the 64 footstep voices of (a), held but never stepping ------------

func _run_g_idle() -> Dictionary:
	var g := _footstep_graph()
	var pbs := []
	for i in 64:
		var pb: WaveGraphPlayback = g.instantiate_playback()
		pb.start(0.0)
		pbs.append(pb)
	return _mix_scene(pbs, func(_c: int) -> void: pass)
