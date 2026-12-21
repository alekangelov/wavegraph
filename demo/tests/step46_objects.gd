extends WGTest
## Object audio, binaural and ambisonics through the bridge: WaveGraphBinaural
## (ILD/ITD direction checks, an AudioStreamPlayer playing it), WaveGraphAmbisonic
## (an AmbiX file written here, rotated with the listener, decoded binaurally
## and to stereo), WaveGraphObjectOutput on the null device (no sound: the
## same output thread and hand-off as Windows spatial audio) with graphs
## following Node3Ds, the object budget folding the rest into the bed, an ADM
## BWF capture parsed back, and the Windows spatial audio probe. Nothing here
## makes a sound.

var rate := 44100.0


func _ready() -> void:
	test_name = "STEP46"
	rate = AudioServer.get_mix_rate()
	WaveGraph.reset_mix_stats()
	_hrtf()
	_binaural_directions()
	await _binaural_player()
	_ambisonics()
	await _object_output()
	_probe()
	await _audit()
	finish()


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
	g.compile()
	return g


func _noise(level := 0.5) -> WaveGraph:
	return _make([["on_play", {}], ["noise", {"level": level}], ["output", {}]],
		[[0, "fire", 1, "start"], [1, "audio", 2, "audio"]])


func _tone(freq := 440.0, level := 0.5) -> WaveGraph:
	return _make([["on_play", {}], ["oscillator", {"frequency": freq, "level": level}], ["output", {}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "audio"]])


## Ear powers and the lag (in samples) of the left ear behind the right.
static func _ears(st: PackedFloat32Array, skip := 1024) -> Dictionary:
	var n := st.size() / 2
	var l := 0.0
	var r := 0.0
	for i in range(skip, n):
		l += st[i * 2] * st[i * 2]
		r += st[i * 2 + 1] * st[i * 2 + 1]
	var best := -1e30
	var lag := 0
	for d in range(-40, 41):
		var s := 0.0
		for i in range(skip + 64, min(n - 64, skip + 6000)):
			s += st[i * 2] * st[(i - d) * 2 + 1]
		if s > best:
			best = s
			lag = d
	return {"l": l / (n - skip), "r": r / (n - skip), "lag": lag}


static func _db(x: float) -> float:
	return 10.0 * log(max(x, 1e-30)) / log(10.0)


func _hrtf() -> void:
	var info := WaveGraphBinaural.hrtf_info()
	check("the built-in HRTF set: %s" % info.get("name", "?"), int(info.get("directions", 0)) == 710, str(info))


func _binaural_directions() -> void:
	var g := _noise()
	var right := _ears(WaveGraphBinaural.render(g, 90.0, 0.0, 0.0, 12000))
	check("binaural +90: right ear louder", _db(right.r / right.l) > 8.0, "%.1f dB" % _db(right.r / right.l))
	check("binaural +90: left ear later (ITD)", right.lag >= int(rate * 0.0004) and right.lag <= int(rate * 0.0009), "%d samples" % right.lag)
	var left := _ears(WaveGraphBinaural.render(g, -90.0, 0.0, 0.0, 12000))
	check("binaural -90: left ear louder, right ear later", _db(left.l / left.r) > 8.0 and left.lag < 0, "%.1f dB, %d" % [_db(left.l / left.r), left.lag])
	var front := _ears(WaveGraphBinaural.render(g, 0.0, 0.0, 0.0, 12000))
	check("binaural ahead: ears match", abs(_db(front.l / front.r)) < 1.0 and abs(front.lag) <= 1, "%.2f dB, lag %d" % [_db(front.l / front.r), front.lag])
	var t := _tone(523.0)
	var a := WaveGraphBinaural.render(t, 30.0, 15.0, 2.0, 4096)
	var b := WaveGraphBinaural.render(t, 30.0, 15.0, 2.0, 4096)
	check("binaural renders are deterministic", a == b)


func _binaural_player() -> void:
	var s := WaveGraphBinaural.new()
	s.graph = _tone(330.0)
	s.azimuth = 60.0
	var p := AudioStreamPlayer.new()
	p.stream = s
	add_child(p)
	p.play()
	await wait_seconds(0.3)
	check("a WaveGraphBinaural plays in an AudioStreamPlayer", p.playing)
	# Move it while it plays (no hitch in the mix; the audit checks allocations).
	for i in 10:
		s.set_from_positions(Transform3D(), Vector3(sin(i * 0.6), 0.0, -cos(i * 0.6)) * 2.0)
		await get_tree().process_frame
	check("set_from_positions: azimuth and distance", abs(s.distance - 2.0) < 0.01, "%.2f m at %.1f deg" % [s.distance, s.azimuth])
	p.stop()
	p.queue_free()


## Writes a first-order AmbiX WAV (16-bit) of a 500 Hz tone at azimuth p_az.
func _write_ambix(path: String, az_deg: float) -> void:
	var frames := 9600
	var f := FileAccess.open(path, FileAccess.WRITE)
	var ch := 4
	f.store_buffer("RIFF".to_ascii_buffer())
	f.store_32(36 + frames * ch * 2)
	f.store_buffer("WAVEfmt ".to_ascii_buffer())
	f.store_32(16)
	f.store_16(1)
	f.store_16(ch)
	f.store_32(48000)
	f.store_32(48000 * ch * 2)
	f.store_16(ch * 2)
	f.store_16(16)
	f.store_buffer("data".to_ascii_buffer())
	f.store_32(frames * ch * 2)
	# ACN/SN3D: W, Y, Z, X; AmbiX azimuth turns left, WaveGraph's right.
	var a := deg_to_rad(-az_deg)
	var gains := [1.0, sin(a), 0.0, cos(a)]
	for i in frames:
		var s := 0.25 * sin(TAU * 500.0 * i / 48000.0)
		for c in ch:
			var v := int(round(clamp(s * gains[c], -1.0, 1.0) * 32767.0))
			f.store_16(v & 0xFFFF)
	f.close()


func _ambisonics() -> void:
	var path := "user://wg_step46_ambix.wav"
	_write_ambix(path, 90.0)
	var amb := WaveGraphAmbisonic.new()
	amb.file = path
	check("an AmbiX file loads (order %d, %.2f s)" % [amb.get_order(), amb.get_clip_length()], amb.get_order() == 1 and amb.get_load_error() == "", amb.get_load_error())
	var bin := _ears(amb.render(8000))
	check("FOA at +90 decoded binaurally: right louder", _db(bin.r / bin.l) > 3.0, "%.1f dB" % _db(bin.r / bin.l))
	amb.set_rotation_degrees(180.0, 0.0, 0.0)
	var turned := _ears(amb.render(8000))
	check("the listener turned around: now the left is louder", _db(turned.l / turned.r) > 3.0, "%.1f dB" % _db(turned.l / turned.r))
	amb.set_rotation_degrees(0.0, 0.0, 0.0)
	amb.output = WaveGraphAmbisonic.OUTPUT_STEREO
	var st := _ears(amb.render(8000))
	check("FOA at +90 decoded to stereo speakers (AllRAD): right louder", _db(st.r / st.l) > 6.0, "%.1f dB" % _db(st.r / st.l))
	var bad := WaveGraphAmbisonic.new()
	var stereo_path := "user://wg_step46_stereo.wav"
	var w := AudioStreamWAV.new()
	w.format = AudioStreamWAV.FORMAT_16_BITS
	w.stereo = true
	w.mix_rate = 48000
	var data := PackedByteArray()
	data.resize(400)
	w.data = data
	w.save_to_wav(stereo_path)
	bad.file = stereo_path
	check("a stereo file is refused as AmbiX", bad.get_order() == 0 and bad.get_load_error() != "", bad.get_load_error())


func _object_output() -> void:
	var out := WaveGraphObjectOutput.new()
	out.device = WaveGraphObjectOutput.DEVICE_NULL
	out.bed_layout = 3
	out.max_objects = 8
	out.null_objects = 2
	out.capture_seconds = 3.0
	add_child(out)
	var cam := Camera3D.new()
	add_child(cam)
	cam.current = true
	check("the null object output opens", out.open() == OK, out.get_last_error())
	var nodes := []
	var ids := []
	var levels := [0.1, 0.4, 0.3]
	for i in 3:
		var n := Node3D.new()
		add_child(n)
		n.position = Vector3(-3.0 + 3.0 * i, 0.0, -4.0)
		nodes.append(n)
		ids.append(out.play(_tone(300.0 + 100.0 * i, levels[i]), n, {"spread": 0.1 * i}))
	check("three graphs play as objects on Node3Ds", ids.min() > 0, str(ids))
	await wait_seconds(0.6)
	var stats := out.get_stats()
	check("budget 2 (the device's): 2 objects, 1 folded into the bed", int(stats.get("objects", -1)) == 2 and int(stats.get("folded", -1)) == 1, str(stats))
	check("the loudest two are the objects", out.is_object(ids[1]) and out.is_object(ids[2]) and not out.is_object(ids[0]))
	var info := out.get_info()
	check("the output thread runs (%d periods, %s)" % [int(info.get("periods", 0)), info.get("state", "")], int(info.get("periods", 0)) > 20 and info.get("state", "") == "running", str(info))
	# A priority wins a slot.
	out.set_object(ids[0], {"priority": 5})
	await wait_seconds(0.2)
	check("a higher priority takes a slot", out.is_object(ids[0]))
	# Move a node: positions follow every frame.
	nodes[1].position = Vector3(4.0, 2.0, 0.0)
	await wait_seconds(0.2)
	out.stop(ids[2])
	var done := [false]
	out.finished.connect(func(id): if id == ids[2]: done[0] = true)
	await wait_seconds(0.2)
	check("a stopped sound fades out and finishes", done[0] and not out.is_playing(ids[2]))
	await wait_seconds(0.5)
	var adm_path := "user://wg_step46_scene.wav"
	var exported := out.export_adm(adm_path)
	check("the capture exports as ADM BWF", exported.has("tracks") and int(exported.get("objects", 0)) >= 2, str(exported))
	var parsed := WaveGraphObjectOutput.inspect_adm(adm_path)
	check("the ADM file parses back: chna, axml, 7.1.4 bed, objects", int(parsed.get("chna_tracks", 0)) == int(parsed.get("channels", -1)) and parsed.get("xml_well_formed", false) and int(parsed.get("direct_speakers", 0)) == 12 and parsed.get("objects", []).size() >= 2, str(parsed).left(300))
	out.stop_all()
	out.close()
	check("close() releases everything", not out.is_open())
	out.queue_free()
	cam.queue_free()
	for n in nodes:
		n.queue_free()


func _probe() -> void:
	var p := WaveGraphObjectOutput.probe(WaveGraphObjectOutput.DEVICE_WINDOWS_SPATIAL)
	# Informational: the machine may or may not have spatial audio on.
	print("STEP46 note: Windows spatial audio: %s, %s, %d dynamic objects, %s" % [p.get("state", "?"), p.get("name", ""), int(p.get("max_objects", 0)), p.get("error", "")])
	check("the Windows spatial probe answers", p.has("state"))


func _audit() -> void:
	var stats := WaveGraph.get_mix_stats()
	if stats.audit:
		check("zero allocations in the audio and output threads", stats.allocations == 0, str(stats.allocations))
		# Positive control: an allocation on the object output's thread is seen.
		var out := WaveGraphObjectOutput.new()
		out.device = WaveGraphObjectOutput.DEVICE_NULL
		add_child(out)
		out.open()
		out.play(_tone(), null, {"azimuth": 20.0})
		WaveGraph.set_audit_force_allocation(true)
		await wait_seconds(0.2)
		WaveGraph.set_audit_force_allocation(false)
		out.close()
		out.queue_free()
		check("the audit sees an allocation on the object output thread", WaveGraph.get_mix_stats().allocations > 0)
	else:
		print("STEP46 note: not an audit build; allocation count not checked")
