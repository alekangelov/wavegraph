extends WGTest
## Workflow tools: bounce to WAV, seeded variations, the templates, the
## profiler, live editing of a running game and gameplay recordings.

const LIVE_PATH := "user://step30_live.wavegraph"
const LASER_PATH := "user://step30_laser.wavegraph"


func _ready() -> void:
	test_name = "STEP30"
	_bounce()
	_variations()
	_templates()
	_costs()
	await _live_edit()
	await _recording()
	finish()


func _rate() -> int:
	return int(AudioServer.get_mix_rate())


# --- Bounce ---------------------------------------------------------------

func _bounce() -> void:
	var g := WGTest.template("footsteps")
	var inputs := {"hardness": 0.7, "speed": 1.0}
	var frames := g.render_voice(inputs, _rate(), [], 7)
	for bits in [16, 24, 32]:
		var path := "user://step30_bounce_%d.wav" % bits
		var err := g.bounce(path, inputs, 1.0, [], 7, bits)
		var wav := _read_wav(path)
		check("bounce writes a %d-bit WAV" % bits, err == OK and wav.get("bits", 0) == bits and wav.get("channels", 0) == 2 and wav.get("rate", 0) == _rate(), str(wav.get("error", "")))
		var samples: PackedVector2Array = wav.get("frames", PackedVector2Array())
		var tolerance := 0.0 if bits == 32 else (1.0 / 32767.0 if bits == 16 else 1.0 / 8388607.0) * 0.51
		var worst := 0.0
		for i in mini(samples.size(), frames.size()):
			worst = maxf(worst, maxf(absf(samples[i].x - clampf(frames[i].x, -1, 1)), absf(samples[i].y - clampf(frames[i].y, -1, 1))))
		check("the %d-bit file matches render_voice" % bits, samples.size() == frames.size() and frames.size() > 0 and worst <= tolerance + 1e-9, "%d vs %d frames, error %.8f" % [samples.size(), frames.size(), worst])
	check("Godot reads the bounce back", AudioStreamWAV.load_from_file("user://step30_bounce_16.wav") != null)
	check("bounce refuses a graph that can't play", WaveGraph.new().bounce("user://step30_none.wav", {}, 1.0) != OK)


func _read_wav(path: String) -> Dictionary:
	var f := FileAccess.open(path, FileAccess.READ)
	if not f:
		return {"error": "can't open"}
	if f.get_buffer(4).get_string_from_ascii() != "RIFF":
		return {"error": "no RIFF"}
	f.get_32()
	if f.get_buffer(4).get_string_from_ascii() != "WAVE":
		return {"error": "no WAVE"}
	var out := {}
	while f.get_position() < f.get_length():
		var tag := f.get_buffer(4).get_string_from_ascii()
		var size := f.get_32()
		if tag == "fmt ":
			out.format = f.get_16()
			out.channels = f.get_16()
			out.rate = f.get_32()
			f.get_32()
			f.get_16()
			out.bits = f.get_16()
			f.seek(f.get_position() + size - 16)
		elif tag == "data":
			var data := f.get_buffer(size)
			var frames := PackedVector2Array()
			var bytes: int = out.bits / 8
			var n := size / (bytes * 2)
			frames.resize(n)
			for i in n:
				var v := Vector2()
				for c in 2:
					var o: int = (i * 2 + c) * bytes
					var s := 0.0
					match int(out.bits):
						16: s = data.decode_s16(o) / 32767.0
						24:
							var raw := data[o] | (data[o + 1] << 8) | (data[o + 2] << 16)
							if raw & 0x800000:
								raw -= 0x1000000
							s = raw / 8388607.0
						32: s = data.decode_float(o)
					if c == 0:
						v.x = s
					else:
						v.y = s
				frames[i] = v
			out.frames = frames
		else:
			f.seek(f.get_position() + size)
	return out


# --- Variations -------------------------------------------------------------

func _variations() -> void:
	var g := WGTest.template("footsteps")
	var inputs := {"hardness": 0.5, "speed": 1.0}
	var n := _rate() / 4
	var renders := []
	for s in range(1, 6):
		renders.append(g.render_voice(inputs, n, [], s))
	var distinct := true
	for i in renders.size():
		for j in range(i + 1, renders.size()):
			distinct = distinct and renders[i] != renders[j]
	check("variations differ by seed", distinct)
	check("a seed always renders the same", g.render_voice(inputs, n, [], 3) == renders[2])
	g.random_seed = 3
	check("using a seed for the graph sounds like its variation", g.render_voice(inputs, n) == renders[2])


# --- Templates --------------------------------------------------------------

func _templates() -> void:
	var rate := _rate()
	for t: Dictionary in WGTest.TEMPLATES:
		var g := WGTest.template(t.id)
		var ok := g != null and g.compile() and g.is_playable()
		var errors := [] if not g else g.get_diagnostics()
		check("template %s compiles" % t.id, ok and errors.is_empty(), str(errors))
		if not ok:
			continue
		var changes := []
		match t.id:
			"laser":
				changes = [{"frame": 512, "input": "fire", "value": true}]
			"gun":
				changes = [{"frame": rate / 2, "input": "release", "value": true}]
		var frames := g.render_voice({}, rate * 2, changes, 11)
		check("template %s is playable" % t.id, peak(frames) > 0.005 and peak(frames) <= 1.5, "peak %.3f, %d frames" % [peak(frames), frames.size()])
		if t.id == "gun":
			check("the gun's release plays the tail and ends", frames.size() < rate * 2 and frames.size() > rate / 2, "%d frames" % frames.size())
		if t.id == "ui_kit":
			var kinds := []
			for k in 4:
				kinds.append(g.render_voice({"kind": k}, rate / 2, [], 1))
			check("the UI kit has four different sounds", kinds[0] != kinds[1] and kinds[1] != kinds[2] and kinds[2] != kinds[3])


# --- Profiler ----------------------------------------------------------------

func _costs() -> void:
	var g := WGTest.template("engine")
	g.render_voice({}, _rate() / 2)
	check("no costs without inspect", g.get_node_costs().is_empty())
	g.set_inspect(true)
	g.render_voice({}, _rate())
	var costs := g.get_node_costs()
	var audio_nodes := []
	for id in g.get_node_ids():
		if g.get_node(id).type in ["oscillator", "filter", "distortion", "limiter"]:
			audio_nodes.append(id)
	var all_positive := not audio_nodes.is_empty()
	for id in audio_nodes:
		all_positive = all_positive and float(costs.get(id, 0.0)) > 0.0
	check("active nodes report a cost with inspect on", all_positive, str(costs))
	var total := 0.0
	for id in costs:
		total += float(costs[id])
	check("costs are µs per second of sound, below real time", total > 0.0 and total < 1e6, "%.1f µs/s" % total)
	g.reset_node_costs()
	check("reset clears the costs", g.get_node_costs().is_empty())
	g.set_inspect(false)
	g.render_voice({}, _rate() / 4)
	check("costs are absent with inspect off", g.get_node_costs().is_empty())


# --- OSC ---------------------------------------------------------------------

# --- Live editing ------------------------------------------------------------

func _live_edit() -> void:
	var src := WGTest.template("engine")
	ResourceSaver.save(src, LIVE_PATH)
	var res: WaveGraph = load(LIVE_PATH)
	check("the game's resource is loaded", res != null and res.is_playable())
	var old_pb := res.instantiate_playback()
	old_pb.start(0.0)
	var old_revision := res.get_revision()
	var edited := WaveGraph.new()
	edited.from_text(src.to_text())
	var extra := edited.add_node("gain", Vector2(0, 900))
	var text := edited.to_text()
	check("a live update reaches the loaded resource", WaveGraph.apply_live_update(LIVE_PATH, text) == 1 and res.has_node(extra) and res.to_text() == text)
	check("and recompiles it", res.get_revision() > old_revision)
	check("a playing voice keeps its program", old_pb.mix_audio(1.0, 512).size() == 512)
	edited.remove_node(extra)
	check("the debugger message runs the same handler", WaveGraph.live_message("update", [LIVE_PATH, edited.to_text()]) and not res.has_node(extra))
	check("graphs that aren't loaded are left alone", WaveGraph.apply_live_update("user://step30_not_loaded.wavegraph", text) == 0)
	await get_tree().process_frame


# --- Recording ---------------------------------------------------------------

func _recording() -> void:
	ResourceSaver.save(WGTest.template("laser"), LASER_PATH)
	var laser: WaveGraph = load(LASER_PATH)
	var player := AudioStreamPlayer.new()
	player.max_polyphony = 2
	add_child(player)
	WaveGraph.live_record_start(64)
	check("recording starts", WaveGraph.live_is_recording())
	player.stream = laser
	player.play()
	await get_tree().process_frame
	player.set("parameters/charge", 0.8)
	player.set("parameters/charge", 0.8) # the same value again is not a change
	laser.fire("fire")
	await get_tree().create_timer(0.05).timeout
	player.set("parameters/charge", 0.2)
	var rec := WaveGraph.live_record_stop()
	player.stop()
	check("recording stops", not WaveGraph.live_is_recording())
	var events: Array = rec.get("events", [])
	var kinds := events.map(func(e: Dictionary) -> String: return e.kind)
	var sets := events.filter(func(e: Dictionary) -> bool: return e.kind == "set")
	check("plays, parameter writes and fires are recorded", kinds.has("play") and kinds.has("fire") and sets.map(func(e: Dictionary) -> float: return snappedf(e.value, 0.01)) == [0.3, 0.8, 0.2], str(events))
	check("events carry the graph path and times", events.all(func(e: Dictionary) -> bool: return e.graph == laser.resource_path) and float(sets[1].t) > float(sets[0].t))
	WaveGraph.live_record_start(16) # the smallest ring
	for i in 24:
		laser.fire("fire")
		await get_tree().create_timer(0.003).timeout
	check("the ring buffer keeps the newest events", (WaveGraph.live_record_stop().events as Array).size() == 16)
	player.queue_free()
	set_meta("recording", rec)




func _settle() -> void:
	await get_tree().process_frame
	await get_tree().process_frame
