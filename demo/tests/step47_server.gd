extends WGTest
## WaveGraphServer: sounds posted on game objects without a player per sound.
## Handles, per-object and per-sound parameters, triggers, stop / stop_all
## with fades, cleanup when a node leaves the tree, batched positions feeding
## the _wg_* spatial inputs, attenuation and pan, category admission and
## stealing through the voice registry, and the bus output players. Ends with
## 1,000 moving emitters: main-thread update cost and audio mixing cost per
## frame (lines starting "STEP47 BENCH").
## Optional: -- --emitters=N --frames=N --only=basics,spatial,parameters,stopping,cleanup,admission,determinism,bench,output

const CHUNK := 512

var rate := 44100.0
var finished_handles: Array[int] = []
var emitters := 1000
var bench_frames := 120
var only: PackedStringArray = []


func _ready() -> void:
	test_name = "STEP47"
	rate = AudioServer.get_mix_rate()
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--emitters="):
			emitters = int(arg.get_slice("=", 1))
		elif arg.begins_with("--frames="):
			bench_frames = int(arg.get_slice("=", 1))
		elif arg.begins_with("--only="):
			only = arg.get_slice("=", 1).split(",")
	WaveGraph.reset_mix_stats()
	WaveGraphServer.get_singleton().finished.connect(func(h: int) -> void: finished_handles.append(h))
	# Offline: the test drives frames and mixes the bus itself.
	WaveGraphServer.set_output_enabled(false)
	WaveGraphServer.set_auto_update(false)
	for section in ["basics", "spatial", "parameters", "stopping", "cleanup", "admission", "determinism", "threads", "bench", "audit", "output"]:
		if only.is_empty() or section in only or section == "audit":
			await call("_" + section)
	finish()


## nodes: [type, props]; wires: [from, pin, to, pin].
func _make(nodes: Array, wires: Array, inputs := []) -> WaveGraph:
	var g := WaveGraph.new()
	for i in inputs:
		g.add_input(i[0], i[1], i[2] if i.size() > 2 else "continuous")
	var ids := []
	for n in nodes:
		var id := g.add_node(n[0], Vector2(ids.size() * 200, 0))
		for k in n[1]:
			g.set_node_property(id, k, n[1][k])
		ids.append(id)
	for w in wires:
		var err := g.connect_pins(ids[w[0]], w[1], ids[w[2]], w[3])
		assert(err == "", "wire %s: %s" % [w, err])
	return g


## A tone with Spatial Info, a "level" parameter and a "ping" trigger.
func _tone(freq := 440.0) -> WaveGraph:
	var g := _make([["on_play", {}], ["oscillator", {"frequency": freq, "level": 0.5}], ["spatial_info", {}], ["input", {"input": "level"}],
		["gain", {}], ["output", {}], ["input", {"input": "ping"}]],
		[[0, "fire", 1, "play"], [1, "audio", 4, "audio"], [3, "value", 4, "gain"], [4, "audio", 5, "audio"], [6, "value", 1, "play"]],
		[["level", "float"], ["ping", "trigger"]])
	g.set_input_property("level", "default", 1.0)
	g.set_input_property("level", "max", 4.0)
	g.compile()
	return g


func _node3d(pos: Vector3) -> Node3D:
	var n := Node3D.new()
	add_child(n)
	n.global_position = pos
	return n


func _frames(n: int) -> PackedVector2Array:
	return WaveGraphServer.mix(n)


static func _peak(f: PackedVector2Array, ch := -1) -> float:
	var p := 0.0
	for v in f:
		p = maxf(p, absf(v.x) if ch == 0 else absf(v.y) if ch == 1 else maxf(absf(v.x), absf(v.y)))
	return p


## A teleport (no velocity spike), then mixes so the gains (one mix) and
## the graph's smoothed inputs reach their new values.
func _settle() -> void:
	WaveGraphServer.update(0.0)
	_frames(CHUNK * 8)


func _basics() -> void:
	var listener := _node3d(Vector3.ZERO)
	WaveGraphServer.set_listener(listener)
	var g := _tone()
	check("the tone compiles", g.is_playable(), str(g.get_diagnostics()))
	var a := _node3d(Vector3(0, 0, -10))
	var h := WaveGraphServer.post(g, a)
	check("post returns a handle", h > 0, str(h))
	check("the sound is playing", WaveGraphServer.is_playing(h))
	check("the object lists its handle", WaveGraphServer.get_handles(a) == PackedInt64Array([h]), str(WaveGraphServer.get_handles(a)))
	check("the handle knows its node", WaveGraphServer.get_node(h) == a)
	check("one voice, one object", WaveGraphServer.get_voice_count() == 1 and WaveGraphServer.get_object_count() == 1)
	var out := _frames(CHUNK)
	check("it sounds through the server's bus mix", _peak(out) > 0.3, "peak %.3f" % _peak(out))
	var path_h := WaveGraphServer.post("res://tests/fixtures/templates/laser.wavegraph", a)
	check("post takes a graph path too", path_h > 0)
	WaveGraphServer.stop(path_h)
	check("a posted sound takes no AudioStreamPlayer", _count_players(get_tree().root) == 0, str(_count_players(get_tree().root)))
	WaveGraphServer.stop_all(a)
	_frames(CHUNK)
	WaveGraphServer.update(0.0)
	a.queue_free()
	g.set_meta("keep", true)


func _count_players(n: Node) -> int:
	var c := 1 if n is AudioStreamPlayer or n is AudioStreamPlayer3D or n is AudioStreamPlayer2D else 0
	for k in n.get_children(true):
		c += _count_players(k)
	return c


func _spatial() -> void:
	var g := _tone()
	var a := _node3d(Vector3(0, 0, -10))
	var h := WaveGraphServer.post(g, a)
	_settle()
	var d := float(WaveGraphServer.get_parameter(h, "_wg_distance"))
	var az := float(WaveGraphServer.get_parameter(h, "_wg_azimuth"))
	check("_wg_distance follows the node", absf(d - 10.0) < 0.01, "%.3f" % d)
	check("ahead is azimuth 0", absf(az) < 0.5, "%.2f" % az)
	var gains := WaveGraphServer.get_gains(h)
	check("ahead at the unit size: unity, centred", absf(gains.x - 1.0) < 0.01 and absf(gains.y - 1.0) < 0.01, str(gains))
	a.global_position = Vector3(10, 0, 0)
	_settle()
	az = float(WaveGraphServer.get_parameter(h, "_wg_azimuth"))
	gains = WaveGraphServer.get_gains(h)
	check("to the right is azimuth 90", absf(az - 90.0) < 0.5, "%.2f" % az)
	check("to the right pans right", gains.x < 0.01 and absf(gains.y - sqrt(2.0)) < 0.01, str(gains))
	var out := _frames(CHUNK)
	check("the mix is in the right channel", _peak(out, 1) > 0.5 and _peak(out, 0) < 0.01, "L %.3f R %.3f" % [_peak(out, 0), _peak(out, 1)])
	a.global_position = Vector3(0, 0, -40)
	_settle()
	gains = WaveGraphServer.get_gains(h)
	check("inverse distance: 40 m is a quarter", absf(gains.x - 0.25) < 0.01, str(gains))
	WaveGraphServer.configure(a, {"attenuation": "linear", "max_distance": 80.0, "exponent": 1.0, "volume_db": -6.0})
	_settle()
	gains = WaveGraphServer.get_gains(h)
	check("configure: linear attenuation and volume", absf(gains.x - 0.5 * db_to_linear(-6.0)) < 0.01, str(gains))
	a.global_position = Vector3(0, 0, -100)
	_settle()
	check("beyond max_distance is silent", WaveGraphServer.get_gains(h) == Vector2.ZERO, str(WaveGraphServer.get_gains(h)))
	# Approach speed from the per-frame positions: 10 m/s toward the listener.
	a.global_position = Vector3(0, 0, -30)
	WaveGraphServer.update(0.0)
	for i in 30:
		a.global_position.z += 10.0 / 60.0
		WaveGraphServer.update(1.0 / 60.0)
		_frames(CHUNK)
	var ap := float(WaveGraphServer.get_parameter(h, "_wg_approach"))
	check("approach speed from the batched positions", absf(ap - 10.0) < 0.5, "%.2f m/s" % ap)
	# A 2D node measures against the 2D listener (viewport centre).
	var n2 := Node2D.new()
	add_child(n2)
	var centre := get_viewport().get_visible_rect().get_center()
	n2.global_position = centre + Vector2(-300, 0)
	var h2 := WaveGraphServer.post(g, n2)
	_settle()
	var g2 := WaveGraphServer.get_gains(h2)
	check("2D: left of the screen centre pans left", g2.x > g2.y and absf(float(WaveGraphServer.get_parameter(h2, "_wg_azimuth")) + 90.0) < 0.5, "%s az %.1f" % [g2, float(WaveGraphServer.get_parameter(h2, "_wg_azimuth"))])
	check("2D: distances in metres (100 px each)", absf(float(WaveGraphServer.get_parameter(h2, "_wg_distance")) - 3.0) < 0.01, str(WaveGraphServer.get_parameter(h2, "_wg_distance")))
	check("2D: linear attenuation over 2000 px", absf(g2.length() / sqrt(2.0) - (1.0 - 300.0 / 2000.0)) < 0.01, str(g2.length() / sqrt(2.0)))
	WaveGraphServer.stop_all(a)
	WaveGraphServer.stop_all(n2)
	_frames(CHUNK)
	WaveGraphServer.update(0.0)
	a.queue_free()
	n2.queue_free()


func _parameters() -> void:
	var g := _tone()
	var a := _node3d(Vector3(0, 0, -10))
	var h1 := WaveGraphServer.post(g, a)
	check("a parameter on the object reaches its sounds", WaveGraphServer.set_parameter(a, "level", 0.0))
	_frames(CHUNK * 8) # the level input is smoothed
	var quiet := _peak(_frames(CHUNK))
	check("level 0 on the object silences it", quiet < 1e-4, "%.5f" % quiet)
	var h2 := WaveGraphServer.post(g, a)
	check("a new sound on the object starts with its parameters", float(WaveGraphServer.get_parameter(h2, "level")) == 0.0, str(WaveGraphServer.get_parameter(h2, "level")))
	check("get_parameter on the object", float(WaveGraphServer.get_parameter(a, "level")) == 0.0)
	WaveGraphServer.set_parameter(h1, "level", 2.0)
	_frames(CHUNK * 8)
	check("a parameter on a handle reaches that sound only", float(WaveGraphServer.get_parameter(h1, "level")) == 2.0 and float(WaveGraphServer.get_parameter(h2, "level")) == 0.0)
	var h3 := WaveGraphServer.post(g, a, {"level": 0.5})
	check("post's own parameters win over the object's", float(WaveGraphServer.get_parameter(h3, "level")) == 0.5)
	check("fire a trigger on a handle", WaveGraphServer.fire(h1, "ping"))
	check("fire on the object reaches every sound", WaveGraphServer.fire(a, "ping"))
	check("fire with an unknown trigger reports false", not WaveGraphServer.fire(h1, "nope"))
	WaveGraphServer.stop_all(a)
	_frames(CHUNK)
	WaveGraphServer.update(0.0)
	a.queue_free()


func _stopping() -> void:
	var g := _tone()
	var a := _node3d(Vector3(0, 0, -10))
	var h := WaveGraphServer.post(g, a)
	var other := WaveGraphServer.post(g, a)
	_frames(CHUNK)
	finished_handles.clear()
	WaveGraphServer.stop(h, 0.1) # 100 ms fade
	check("stop: not playing any more", not WaveGraphServer.is_playing(h))
	var first := _frames(int(rate * 0.05))
	check("stop fades instead of cutting", _peak(first.slice(0, 64)) > 0.6, "%.3f" % _peak(first.slice(0, 64)))
	WaveGraphServer.update(0.0)
	check("the voice lives while it fades", WaveGraphServer.get_voice_count() == 2 and finished_handles.is_empty())
	_frames(int(rate * 0.06))
	WaveGraphServer.update(0.0)
	check("the fade done, it finishes", finished_handles == [h], str(finished_handles))
	check("the other sound keeps playing", WaveGraphServer.is_playing(other) and WaveGraphServer.get_handles(a) == PackedInt64Array([other]))
	WaveGraphServer.stop_all(a, 0.0)
	_frames(CHUNK)
	WaveGraphServer.update(0.0)
	check("stop_all: the object has no sounds left", WaveGraphServer.get_handles(a).is_empty() and WaveGraphServer.get_voice_count() == 0, str(WaveGraphServer.get_voice_count()))
	# A graph that ends by itself finishes by itself.
	var shot := _make([["on_play", {}], ["random_clip", {"sets": [{"clips": ["res://tests/fixtures/click_2ms.wav"]}]}], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	shot.compile()
	finished_handles.clear()
	var hs := WaveGraphServer.post(shot, a)
	for i in 40:
		_frames(CHUNK)
		WaveGraphServer.update(0.0)
		if not finished_handles.is_empty():
			break
	check("a one-shot that ends is collected", finished_handles == [hs], "%s (%d voices)" % [finished_handles, WaveGraphServer.get_voice_count()])
	a.queue_free()


func _cleanup() -> void:
	var g := _tone()
	var a := _node3d(Vector3(0, 0, -10))
	WaveGraphServer.set_parameter(a, "level", 0.7)
	var h1 := WaveGraphServer.post(g, a)
	var h2 := WaveGraphServer.post(g, a)
	finished_handles.clear()
	a.queue_free()
	await get_tree().process_frame
	check("leaving the tree stops the object's sounds", not WaveGraphServer.is_playing(h1) and not WaveGraphServer.is_playing(h2))
	_frames(int(rate * 0.05))
	WaveGraphServer.update(0.0)
	finished_handles.sort()
	check("and they finish", finished_handles == [h1, h2], str(finished_handles))
	check("the object is forgotten", WaveGraphServer.get_object_count() == 0 and WaveGraphServer.get_voice_count() == 0)


func _admission() -> void:
	var mixer := WaveGraphMixer.get_singleton()
	var g := _tone()
	g.category = "srv_refuse"
	mixer.set_category("srv_refuse", {"max_voices": 2, "steal": "refuse_new"})
	var a := _node3d(Vector3(0, 0, -5))
	var h1 := WaveGraphServer.post(g, a)
	var h2 := WaveGraphServer.post(g, a)
	var h3 := WaveGraphServer.post(g, a)
	check("the category's limit refuses the third voice", h1 > 0 and h2 > 0 and h3 == 0, "%d %d %d" % [h1, h2, h3])
	check("the registry counts the server's voices", mixer.get_category_voice_count("srv_refuse") == 2, str(mixer.get_category_voice_count("srv_refuse")))
	WaveGraphServer.stop_all(a)
	_frames(CHUNK)
	WaveGraphServer.update(0.0)
	# Farthest is stolen: the server's distances reach the registry.
	var gf := _tone()
	gf.category = "srv_far"
	mixer.set_category("srv_far", {"max_voices": 2, "steal": "farthest"})
	var near := _node3d(Vector3(0, 0, -5))
	var far := _node3d(Vector3(0, 0, -50))
	var mid := _node3d(Vector3(0, 0, -10))
	var hn := WaveGraphServer.post(gf, near)
	var hf := WaveGraphServer.post(gf, far)
	finished_handles.clear()
	var hm := WaveGraphServer.post(gf, mid)
	for i in 4:
		_frames(CHUNK)
	WaveGraphServer.update(0.0)
	check("the farthest object's voice is stolen", finished_handles == [hf] and WaveGraphServer.is_playing(hn) and WaveGraphServer.is_playing(hm), "%s" % [finished_handles])
	for n in [near, far, mid, a]:
		WaveGraphServer.stop_all(n)
	_frames(CHUNK)
	WaveGraphServer.update(0.0)
	for n in [near, far, mid, a]:
		n.queue_free()


func _determinism() -> void:
	var sums := []
	for run in 2:
		var g := _tone(330.0)
		var nodes := []
		for i in 8:
			var n := _node3d(Vector3(cos(i) * 8.0, 0, sin(i) * 8.0))
			nodes.append(n)
			WaveGraphServer.post(g, n, {"level": 0.2 + 0.1 * i})
		var sum := 0.0
		for c in 20:
			for k in nodes.size():
				nodes[k].global_position.x += 0.05 * k
			WaveGraphServer.update(1.0 / 60.0)
			for v in _frames(CHUNK):
				sum += absf(v.x) * 3.0 + absf(v.y)
		sums.append(sum)
		for n in nodes:
			WaveGraphServer.stop_all(n)
		_frames(CHUNK)
		WaveGraphServer.update(0.0)
		for n in nodes:
			n.queue_free()
	check("same scene, same output (bit for bit)", sums[0] == sums[1] and sums[0] > 0.0, "%.6f vs %.6f" % sums)


## Voices on several threads (set_voice_threads): the same scene on 1 and 4
## threads gives the same bits. Tones of four graphs (independent voices) and
## picked clips of one graph (its voices share the graph's random state and
## render in order on one thread).
func _threads() -> void:
	var listener := _node3d(Vector3.ZERO)
	WaveGraphServer.set_listener(listener)
	var tones := [_tone(220.0), _tone(277.0), _tone(330.0), _tone(415.0)]
	var picks := _make([["on_play", {}], ["random_clip", {"sets": [{"clips": ["res://sounds/gravel_1.wav", "res://sounds/gravel_2.wav", "res://sounds/gravel_3.wav"]}], "no_repeat": 1}],
		["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	var outs := []
	for threads in [1, 4]:
		check("set_voice_threads(%d)" % threads, WaveGraphServer.set_voice_threads(threads) == threads and WaveGraphServer.get_voice_threads() == threads, str(WaveGraphServer.get_voice_threads()))
		picks.set_random_seed(5)
		WaveGraphServer.reset_stats()
		var nodes := []
		var out := PackedVector2Array()
		for i in 24:
			var n := _node3d(Vector3(cos(i) * 6.0, 0, sin(i) * 6.0 - 2.0))
			nodes.append(n)
			WaveGraphServer.post(picks if i % 3 == 0 else tones[i % 4], n, {} if i % 3 == 0 else {"level": 0.05 + 0.01 * i})
		for c in 30:
			for k in nodes.size():
				nodes[k].global_position.x += 0.03 * (k % 5 - 2)
			WaveGraphServer.update(1.0 / 60.0)
			out.append_array(_frames(CHUNK))
		var st := WaveGraphServer.get_stats()
		if threads > 1:
			check("4 threads: calls ran in parallel", int(st["parallel_calls"]) > 20 and int(st["voice_threads"]) == 4, str(st["parallel_calls"]))
		outs.append(out)
		for n in nodes:
			WaveGraphServer.stop_all(n)
		_frames(CHUNK)
		WaveGraphServer.update(0.0)
		for n in nodes:
			n.queue_free()
	WaveGraphServer.set_voice_threads(1)
	check("1 and 4 threads: the same bits", outs[0] == outs[1] and _peak(outs[0]) > 0.05, "peak %.3f" % _peak(outs[0]))
	listener.queue_free()


## 1,000 emitters on moving nodes, in three scenes:
## - audible: every emitter in earshot (a tone through a distance curve and a
##   filter): the worst case, all 1,000 graphs render;
## - culled: the same emitters with a 50 m max distance, so most of them are
##   out of earshot and go virtual (a typical open world);
## - idle: 1,000 footstep-like graphs held between triggers, one step per
##   object every second or so.
## Main thread: the server's per-frame update (positions read, velocities, one
## batch to the runtime). Audio thread: the bus mix of every voice, per
## 512-frame callback.
func _bench() -> void:
	var listener := _node3d(Vector3.ZERO)
	WaveGraphServer.set_listener(listener)
	var mixer := WaveGraphMixer.get_singleton()
	for mode in ["audible", "culled", "idle"]:
		var g: WaveGraph
		if mode == "idle":
			g = _make([["input", {"input": "step"}], ["random_clip", {"sets": [{"clips": ["res://sounds/gravel_1.wav", "res://sounds/gravel_2.wav", "res://sounds/gravel_3.wav"]}], "no_repeat": 1}],
				["play_clip", {}], ["spatial_info", {}], ["curve", {"points": [0.0, 1.0, 60.0, 0.2]}], ["gain", {}], ["output", {"hold": true}]],
				[[0, "value", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [3, "distance", 4, "x"], [4, "y", 5, "gain"], [2, "audio", 5, "audio"], [5, "audio", 6, "audio"]],
				[["step", "trigger"]])
		else:
			g = _make([["on_play", {}], ["oscillator", {"frequency": 220.0, "level": 0.05}], ["spatial_info", {}], ["curve", {"points": [0.0, 1.0, 60.0, 0.2]}],
				["gain", {}], ["filter", {"cutoff": 4000.0}], ["output", {}]],
				[[0, "fire", 1, "play"], [2, "distance", 3, "x"], [3, "y", 4, "gain"], [1, "audio", 4, "audio"], [4, "audio", 5, "audio"], [5, "audio", 6, "audio"]])
		g.virtualize = true
		g.compile()
		WaveGraphServer.set_defaults(false, {"max_distance": 50.0 if mode == "culled" else 0.0})
		var nodes: Array[Node3D] = []
		for i in emitters:
			var ang := TAU * float(i) / float(emitters)
			var r := 5.0 + float(i % 50) * 4.0 # 5-201 m
			nodes.append(_node3d(Vector3(cos(ang) * r, 0.0, sin(ang) * r)))
		var t_post := Time.get_ticks_usec()
		var handles := []
		for n in nodes:
			handles.append(WaveGraphServer.post(g, n))
		t_post = Time.get_ticks_usec() - t_post
		check("%s: %d emitters are playing" % [mode, emitters], WaveGraphServer.get_voice_count() == emitters, str(WaveGraphServer.get_voice_count()))
		var base := WaveGraphServer.get_stats()
		var update_us := 0.0
		var update_max := 0.0
		var move_us := 0.0
		var chunks_per_frame := maxi(1, int(round(rate / 60.0 / CHUNK)))
		var virtual_max := 0
		for f in bench_frames:
			var tm := Time.get_ticks_usec()
			for i in nodes.size():
				nodes[i].position.y = sin(float(f) * 0.05 + float(i)) # everything moves every frame
			if mode == "idle":
				for i in range(f % 60, emitters, 60): # each object steps about once a second
					WaveGraphServer.fire(handles[i], "step")
			move_us += Time.get_ticks_usec() - tm
			var t0 := Time.get_ticks_usec()
			WaveGraphServer.update(1.0 / 60.0)
			var u := float(Time.get_ticks_usec() - t0)
			update_us += u
			update_max = maxf(update_max, u)
			for c in chunks_per_frame:
				WaveGraphServer.mix(CHUNK)
			virtual_max = maxi(virtual_max, mixer.get_virtual_voice_count())
		var st := WaveGraphServer.get_stats()
		var calls: int = st.mix_calls - int(base.mix_calls)
		var mix_us: float = (float(st.mix_seconds_total) - float(base.mix_seconds_total)) * 1e6 / maxf(1.0, float(calls))
		var period_us := CHUNK / rate * 1e6
		print("STEP47 BENCH emitters=%d mode=%s main_update_us=%.1f main_update_max_us=%.1f post_all_us=%.0f mix_us_per_callback=%.1f callback_period_us=%.0f audio_core_share=%.1f%% virtual=%d" % [
			emitters, mode, update_us / bench_frames, update_max, float(t_post), mix_us, period_us, 100.0 * mix_us / period_us, virtual_max])
		print("STEP47 BENCH emitters=%d mode=%s per_emitter main_us=%.3f audio_us_per_callback=%.3f (moving the nodes in GDScript: %.1f us/frame, not counted)" % [
			emitters, mode, update_us / bench_frames / emitters, mix_us / emitters, move_us / bench_frames])
		check_time("%s: the main-thread update of %d emitters fits in a quarter of a 60 fps frame" % [mode, emitters], update_us / bench_frames, time_budget(4000.0), "%.1f us" % (update_us / bench_frames), true)
		if mode != "audible": # 1,000 graphs all rendering is beyond one core; it's reported, not required
			check_time("%s: mixing %d emitters keeps up with real time" % [mode, emitters], mix_us, time_budget(period_us), "%.1f us per %.0f us callback" % [mix_us, period_us], true)
		if mode == "culled":
			check("culled: out-of-earshot emitters go virtual", virtual_max > emitters / 2, "%d of %d" % [virtual_max, emitters])
		for n in nodes:
			n.queue_free()
		await_free()
		_frames(int(rate * 0.05))
		WaveGraphServer.update(0.0)
		check("%s: every emitter cleaned up" % mode, WaveGraphServer.get_voice_count() == 0, str(WaveGraphServer.get_voice_count()))
	WaveGraphServer.set_defaults(false, {"max_distance": 0.0})
	listener.queue_free()


## queue_free'd nodes leave the tree at the end of the frame; remove them now.
func await_free() -> void:
	for c in get_children():
		if c.is_queued_for_deletion():
			remove_child(c)


func _audit() -> void:
	var stats := WaveGraph.get_mix_stats()
	if stats.audit:
		check("zero allocations while the server mixes", stats.allocations == 0, str(stats.allocations))
		# Positive control: the audit sees an allocation in the server's mix path.
		var n := _node3d(Vector3(0, 0, -5))
		WaveGraphServer.post(_tone(), n)
		WaveGraph.set_audit_force_allocation(true)
		_frames(CHUNK)
		WaveGraph.set_audit_force_allocation(false)
		check("the audit catches an allocation in the server's mix", WaveGraph.get_mix_stats().allocations > 0)
		WaveGraphServer.stop_all(n)
		_frames(CHUNK)
		WaveGraphServer.update(0.0)
		n.queue_free()
	else:
		print("STEP47 note: not an audit build; allocation count not checked")


## The real output: one AudioStreamPlayer per bus, mixed by Godot's audio thread.
func _output() -> void:
	WaveGraphServer.set_output_enabled(true)
	WaveGraphServer.set_auto_update(true)
	var g := _tone()
	var a := _node3d(Vector3(0, 0, -10))
	var base := WaveGraphServer.get_stats()
	var h := WaveGraphServer.post(g, a, {"level": 0.01})
	for i in 30:
		await get_tree().process_frame
	var st := WaveGraphServer.get_stats()
	check("one bus player, not one per sound", _count_players(get_tree().root) == 1, str(_count_players(get_tree().root)))
	check("Godot's audio thread mixes the bus", int(st.mix_calls) > int(base.mix_calls), "%d calls" % (int(st.mix_calls) - int(base.mix_calls)))
	check("the frame hook updates positions", int(st.updates) > int(base.updates))
	var emit := WaveGraphServer.get_emitters()
	check("get_emitters lists the object and its sound", emit.size() == 1 and emit[0].sounds[0].handle == h and String(emit[0].object).ends_with(a.name), str(emit))
	WaveGraphServer.stop_all(a)
	await get_tree().process_frame
	a.queue_free()
	# Like the players finish() stops: the bus player lets go of its playback
	# while the audio server still runs, so nothing is left at exit.
	WaveGraphServer.set_output_enabled(false)
	await get_tree().create_timer(0.2).timeout # a few audio callbacks: the audio server lets the playback go
