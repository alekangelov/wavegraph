extends WGTest
## Graphs that know about the game world: Spatial Info (hidden _wg_ inputs),
## the 3D/2D emitters (listener-relative math, occlusion rays, reverb zones,
## approach speed), Doppler, Impact (threshold and cooldown) and captions.

var rate := 44100.0
var captions: Array = []


func _ready() -> void:
	test_name = "STEP26"
	rate = AudioServer.get_mix_rate()
	WaveGraphCaptions.caption.connect(func(text: String, dir: float, loud: float, dur: float, src: Object) -> void:
		captions.append({"text": text, "direction": dir, "loudness": loud, "duration": dur, "source": src}))
	WaveGraph.reset_mix_stats()
	_spatial_inputs()
	_parameter_lists()
	_measure_math()
	_doppler()
	_impact()
	_captions()
	_examples()
	await _scene()
	_audit() # offline renders above plus the players mixed on the audio thread
	finish()


## nodes: [type, props]; wires: [from, pin, to, pin].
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
	return g


static func _peak(f: PackedVector2Array, from := 0, to := -1) -> float:
	var p := 0.0
	for i in range(from, f.size() if to < 0 else mini(to, f.size())):
		p = maxf(p, maxf(absf(f[i].x), absf(f[i].y)))
	return p


## Oscillator -> Gain (Curve of Spatial Info's distance: 0 m = 1, 10 m = 0) -> Output.
func _distance_graph() -> WaveGraph:
	return _make([["on_play", {}], ["oscillator", {"frequency": 440.0, "level": 0.5}], ["spatial_info", {}], ["curve", {"points": [0.0, 1.0, 10.0, 0.0]}], ["gain", {}], ["output", {}]],
		[[0, "fire", 1, "play"], [2, "distance", 3, "x"], [3, "y", 4, "gain"], [1, "audio", 4, "audio"], [4, "audio", 5, "audio"]])


func _spatial_inputs() -> void:
	var g := _distance_graph()
	check("spatial graph compiles", g.compile(), str(g.get_diagnostics()))
	var near := g.render_voice({"_wg_distance": 0.0}, int(rate * 0.2))
	var far := g.render_voice({"_wg_distance": 8.0}, int(rate * 0.2))
	check("distance reaches the graph", _peak(near) > 0.45 and absf(_peak(far) - 0.1) < 0.02, "near %.3f far %.3f" % [_peak(near), _peak(far)])
	var moving := g.render_voice({"_wg_distance": 0.0}, int(rate * 0.5), [{"frame": int(rate * 0.2), "input": "_wg_distance", "value": 5.0}])
	var before := _peak(moving, int(rate * 0.1), int(rate * 0.2))
	var after := _peak(moving, int(rate * 0.35), int(rate * 0.5))
	check("distance changes follow while playing", absf(before - 0.5) < 0.02 and absf(after - 0.25) < 0.02, "%.3f -> %.3f" % [before, after])
	# Smoothed like a continuous input: no jump at the change.
	var at := int(rate * 0.2)
	var step := _peak(moving, at, at + int(rate * 0.005))
	check("world inputs are smoothed", step > 0.4, "%.3f in the first 5 ms" % step)


func _parameter_lists() -> void:
	var g := _distance_graph()
	g.compile()
	var player := AudioStreamPlayer3D.new()
	add_child(player)
	player.stream = g
	var names := _parameters(player)
	check("a spatial graph lists the hidden world parameters", names == ["_wg_distance", "_wg_azimuth", "_wg_elevation", "_wg_approach", "_wg_occlusion", "_wg_room", "_wg_source", "_wg_obstruction", "_wg_diffraction", "_wg_path_distance", "_wg_listener_room", "_wg_reflections"], str(names))
	var foot_player := AudioStreamPlayer.new()
	add_child(foot_player)
	foot_player.stream = load("res://footsteps.wavegraph")
	var foot_names := _parameters(foot_player)
	check("old graphs' parameter lists are unchanged", foot_names == ["surface", "speed"], str(foot_names))
	foot_player.queue_free()
	player.set("parameters/_wg_distance", 7.5)
	check("the player forwards hidden parameters", is_equal_approx(float(player.get("parameters/_wg_distance")), 7.5), str(player.get("parameters/_wg_distance")))
	var listed := player.get_property_list().filter(func(p: Dictionary) -> bool: return String(p.name).begins_with("parameters/_wg_"))
	check("hidden parameters stay out of the inspector and saved scenes", listed.all(func(p: Dictionary) -> bool: return p.usage & (PROPERTY_USAGE_EDITOR | PROPERTY_USAGE_STORAGE) == 0), str(listed.size()))
	player.queue_free()
	var bad := _distance_graph()
	bad.add_input("_wg_room", "float", "continuous")
	check("a user input can't take a reserved world name", not bad.compile())


func _parameters(player: Node) -> Array:
	return player.get_property_list().filter(func(p: Dictionary) -> bool: return String(p.name).begins_with("parameters/")).map(func(p: Dictionary) -> String: return String(p.name).trim_prefix("parameters/"))


func _measure_math() -> void:
	var I := Transform3D.IDENTITY
	var cases := [
		[I, Vector3(0, 0, -5), Vector3(5, 0, 0), "ahead"],
		[I, Vector3(3, 0, 0), Vector3(3, 90, 0), "right"],
		[I, Vector3(-3, 0, 0), Vector3(3, -90, 0), "left"],
		[I, Vector3(0, 0, 4), Vector3(4, 180, 0), "behind"],
		[I, Vector3(0, 2, -2), Vector3(sqrt(8.0), 0, 45), "above"],
		[Transform3D(Basis(Vector3.UP, PI / 2), Vector3(10, 0, 0)), Vector3(5, 0, 0), Vector3(5, 0, 0), "turned listener"],
	]
	var ok := true
	var detail := ""
	for c in cases:
		var r: Vector3 = WaveGraphEmitter3D.measure(c[0], c[1])
		if not r.is_equal_approx(c[2]) and (r - c[2]).length() > 1e-3:
			ok = false
			detail += "%s: %s " % [c[3], r]
	check("3D distance, azimuth and elevation", ok, detail)
	var r2a: Vector3 = WaveGraphEmitter2D.measure(Transform2D(0.0, Vector2(100, 100)), Vector2(100, 0), 100.0)
	var r2b: Vector3 = WaveGraphEmitter2D.measure(Transform2D.IDENTITY, Vector2(200, 0), 100.0)
	check("2D distance and azimuth (0 = up)", r2a.is_equal_approx(Vector3(1, 0, 0)) and r2b.is_equal_approx(Vector3(2, 90, 0)), "%s %s" % [r2a, r2b])


func _doppler() -> void:
	for speed: float in [30.0, -30.0, 0.0]:
		var g := _make([["on_play", {}], ["oscillator", {"frequency": 440.0, "level": 0.5}], ["doppler", {"speed": speed}], ["output", {}]],
			[[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, "audio", 3, "audio"]])
		check("doppler compiles", g.compile(), str(g.get_diagnostics()))
		var out := g.render_voice({}, int(rate * 1.3))
		var f := WGTest.measure_frequency(out, 0, int(rate * 0.3), int(rate * 1.3), rate)
		var want := 440.0 * 343.0 / (343.0 - speed)
		check("doppler at %+.0f m/s gives %.1f Hz" % [speed, want], absf(f - want) / want < 0.01, "%.1f Hz" % f)
		if speed == 0.0:
			var lvl := _peak(out, int(rate * 0.3))
			check("doppler at rest passes the sound through", absf(lvl - 0.5) < 0.01, "%.3f" % lvl)


## Trigger input "hit" -> Impact -> Caption("Hit {input}" with Impact's Gain).
func _impact_graph(scope := "voice", speed_input := "speed") -> WaveGraph:
	var g := WaveGraph.new()
	g.add_input("hit", "trigger", "continuous")
	g.add_input(speed_input, "float", "continuous")
	g.set_input_property(speed_input, "max", 100.0)
	g.set_input_property(speed_input, "smoothing_ms", 0.0)
	var ids := []
	for n in [["input", {"input": "hit"}], ["input", {"input": speed_input}], ["impact", {"mass": 1.0, "scope": scope}], ["caption", {"text": "Hit {input}"}], ["output", {"hold": true}]]:
		var id := g.add_node(n[0], Vector2(ids.size() * 200, 0))
		for k in n[1]:
			g.set_node_property(id, k, n[1][k])
		ids.append(id)
	for w in [[0, "value", 2, "hit"], [1, "value", 2, "speed"], [2, "passed", 3, "show"], [2, "gain", 3, "input"]]:
		var err := g.connect_pins(ids[w[0]], w[1], ids[w[2]], w[3])
		assert(err == "", "wire %s: %s" % [w, err])
	return g


func _impact() -> void:
	var g := _impact_graph()
	check("impact graph compiles", g.compile(), str(g.get_diagnostics()))
	WaveGraphCaptions.poll()
	captions.clear()
	var f := func(frame: int) -> Dictionary: return {"frame": frame, "input": "hit", "value": true}
	g.render_voice({"speed": 2.0}, int(rate * 0.5), [
		f.call(0), # 2 J: passes
		f.call(int(rate * 0.02)), # 20 ms later: inside the 80 ms cooldown
		f.call(int(rate * 0.15)), # passes
		{"frame": int(rate * 0.3), "input": "speed", "value": 0.5},
		f.call(int(rate * 0.32)), # 0.125 J: under the 0.5 J threshold
	])
	WaveGraphCaptions.poll()
	var texts := captions.map(func(c: Dictionary) -> String: return c.text)
	check("impact passes hits above the threshold, once per cooldown", texts.size() == 2, str(texts))
	# gain = 0.15 + 0.85 * ln(2 / 0.5) / ln(200 / 0.5)
	check("impact gain follows energy", texts.size() > 0 and texts[0] == "Hit 0.35", str(texts))
	# Graph scope: a second voice inside the cooldown is ignored too.
	var gs := _impact_graph("graph")
	gs.set_node_property(3, "cooldown", 5000.0)
	check("graph-scope impact compiles", gs.compile(), str(gs.get_diagnostics()))
	captions.clear()
	gs.render_voice({"speed": 3.0}, 512, [f.call(0)])
	gs.render_voice({"speed": 3.0}, 512, [f.call(0)])
	WaveGraphCaptions.poll()
	check("graph-scope impact cooldown spans voices", captions.size() == 1, str(captions.size()))


func _captions() -> void:
	var g := _make([["on_play", {}], ["caption", {"text": "Door opens {direction}", "priority": 2.0, "duration": 1500.0}], ["output", {}]], [[0, "fire", 1, "show"]])
	check("caption graph compiles (a caption is kept without reaching the Output)", g.compile(), str(g.get_diagnostics()))
	var src := Node.new()
	add_child(src)
	var id: int = WaveGraphCaptions.register_source(src)
	captions.clear()
	g.render_voice({"_wg_azimuth": 90.0, "_wg_distance": 5.0, "_wg_occlusion": 0.5, "_wg_source": id}, 1024)
	WaveGraphCaptions.poll()
	var c: Dictionary = captions[0] if captions.size() == 1 else {}
	check("caption signal carries substituted text", c.get("text", "") == "Door opens right", str(c))
	check("caption carries direction, loudness, duration and source", is_equal_approx(c.get("direction", 0.0), 90.0) and is_equal_approx(c.get("loudness", 0.0), 0.75) and is_equal_approx(c.get("duration", 0.0), 1.5) and c.get("source") == src, str(c))
	captions.clear()
	g.render_voice({}, 1024)
	WaveGraphCaptions.poll()
	check("a caption without an emitter is non-directional", captions.size() == 1 and captions[0].text == "Door opens nearby" and captions[0].source == null and captions[0].loudness == 1.0, str(captions))
	WaveGraphCaptions.min_priority = 3
	captions.clear()
	g.render_voice({}, 1024)
	WaveGraphCaptions.poll()
	check("min_priority filters captions", captions.is_empty())
	WaveGraphCaptions.min_priority = 0
	WaveGraphCaptions.unregister_source(id)
	src.queue_free()


func _examples() -> void:
	var occ: WaveGraph = load("res://examples/world/world_occlusion.wavegraph")
	check("occlusion example compiles", occ.compile(), str(occ.get_diagnostics()))
	var open := occ.render_voice({"_wg_occlusion": 0.0}, int(rate * 0.5))
	var hidden := occ.render_voice({"_wg_occlusion": 1.0}, int(rate * 0.5))
	var a := _peak(open, int(rate * 0.2))
	var b := _peak(hidden, int(rate * 0.2))
	check("occlusion lowers the sound", b < a * 0.5 and b > 0.0, "open %.3f occluded %.3f" % [a, b])
	var hall := occ.render_voice({"_wg_room": 2}, int(rate * 1.5))
	var dry := occ.render_voice({"_wg_room": 0}, int(rate * 1.5))
	var diff := 0.0
	for i in range(int(rate * 1.0), int(rate * 1.5)):
		diff = maxf(diff, absf(hall[i].x - dry[i].x))
	check("the room picks a different reverb", diff > 0.01, "%.3f" % diff)
	var passby: WaveGraph = load("res://examples/world/world_passby.wavegraph")
	check("pass-by example (with the whoosh sub-graph) compiles", passby.compile(), str(passby.get_diagnostics()))
	var by := passby.render_voice({"_wg_distance": 3.0, "_wg_approach": 20.0}, int(rate * 0.5), [{"frame": int(rate * 0.25), "input": "_wg_approach", "value": -20.0}])
	check("pass-by plays", _peak(by, int(rate * 0.1)) > 0.05, "%.3f" % _peak(by, int(rate * 0.1)))
	var imp: WaveGraph = load("res://examples/world/impact.wavegraph")
	check("impact example compiles", imp.compile(), str(imp.get_diagnostics()))
	var hit := imp.render_voice({"impact_speed": 4.0, "impact_mass": 2.0, "impact_material": 2}, int(rate * 0.5))
	var touch := imp.render_voice({"impact_speed": 0.1, "impact_mass": 2.0, "impact_material": 2}, int(rate * 0.5))
	check("impact example: a hit sounds, a touch doesn't", _peak(hit) > 0.05 and _peak(touch) == 0.0, "%.3f %.3f" % [_peak(hit), _peak(touch)])
	WaveGraphCaptions.poll()
	captions.clear()


func _audit() -> void:
	var stats := WaveGraph.get_mix_stats()
	if stats.audit:
		check("zero allocations in the audio path for world nodes", stats.allocations == 0, str(stats.allocations))
	else:
		print("STEP26 note: not an audit build; allocation count not checked")


## A real scene: camera, a playing 3D player with an emitter, walls, a zone.
func _scene() -> void:
	var cam := Camera3D.new()
	add_child(cam)
	cam.make_current()
	var g := _make([["on_play", {}], ["oscillator", {"frequency": 220.0, "level": 0.2}], ["spatial_info", {}], ["curve", {"points": [0.0, 1.0, 50.0, 0.0]}],
		["gain", {}], ["caption", {"text": "Hum {direction}"}], ["output", {}]],
		[[0, "fire", 1, "play"], [0, "fire", 5, "show"], [2, "distance", 3, "x"], [3, "y", 4, "gain"], [1, "audio", 4, "audio"], [4, "audio", 6, "audio"]])
	g.compile()
	var player := AudioStreamPlayer3D.new()
	player.stream = g
	player.position = Vector3(0, 0, -10)
	add_child(player)
	var emitter := WaveGraphEmitter3D.new()
	emitter.occlusion_smoothing = 0.001
	emitter.occlusion_rate_hz = 60.0
	emitter.occlusion_spread = 1.0
	player.add_child(emitter)
	var zone := WaveGraphReverbZone3D.new()
	zone.zone = 2
	var zs := CollisionShape3D.new()
	zs.shape = BoxShape3D.new()
	(zs.shape as BoxShape3D).size = Vector3(4, 4, 4)
	zone.add_child(zs)
	zone.position = Vector3(0, 0, -10)
	add_child(zone)
	captions.clear()
	await get_tree().process_frame # the emitter pushes its first values once it's ready
	player.play()
	for i in 6:
		await get_tree().physics_frame
	check("emitter measures distance and azimuth", absf(emitter.distance - 10.0) < 0.01 and absf(emitter.azimuth) < 0.01, "%.3f m %.2f deg" % [emitter.distance, emitter.azimuth])
	check("emitter pushes to the player", absf(float(player.get("parameters/_wg_distance")) - 10.0) < 0.01)
	check("no occlusion in the open", emitter.occlusion < 0.01, str(emitter.occlusion))
	check("reverb zone found", emitter.room == 2, str(emitter.room))
	var waited := 0.0
	while captions.is_empty() and waited < 1.0: # the audio thread mixes in real time
		await get_tree().process_frame
		waited += get_process_delta_time()
	check("captions from a playing player arrive by themselves", captions.size() == 1 and captions[0].text == "Hum ahead" and captions[0].source == emitter, str(captions))

	# A wall between: fully occluded. A narrow post: soft (centre and the two
	# vertical rays blocked, the side rays pass).
	var wall := StaticBody3D.new()
	var ws := CollisionShape3D.new()
	ws.shape = BoxShape3D.new()
	(ws.shape as BoxShape3D).size = Vector3(6, 6, 0.5)
	wall.add_child(ws)
	wall.position = Vector3(0, 0, -5)
	add_child(wall)
	for i in 6:
		await get_tree().physics_frame
	check("a wall occludes", emitter.occlusion > 0.95, str(emitter.occlusion))
	(ws.shape as BoxShape3D).size = Vector3(0.6, 6, 0.5)
	for i in 6:
		await get_tree().physics_frame
	check("a narrow post occludes partly (soft occlusion)", absf(emitter.occlusion - 0.6) < 0.05, str(emitter.occlusion))
	wall.queue_free()

	# Approach speed: the source moves towards the listener at 10 m/s.
	for i in 20:
		player.position.z += 10.0 / Engine.physics_ticks_per_second
		await get_tree().physics_frame
	check("approach speed", absf(emitter.approach_speed - 10.0) < 0.5, "%.2f m/s" % emitter.approach_speed)
	check("loudness for captions", emitter.get_caption_loudness() > 0.0 and emitter.get_caption_loudness() <= 1.0, str(emitter.get_caption_loudness()))
	player.stop()
	await get_tree().physics_frame
	var frozen := emitter.distance
	player.position.z = -30.0
	for i in 3:
		await get_tree().physics_frame
	check("an idle player isn't measured", emitter.distance == frozen)

	# Impact emitter: a direct call (physics contacts are covered by the engine).
	var body := RigidBody3D.new()
	body.mass = 2.0
	body.gravity_scale = 0.0
	var ip := AudioStreamPlayer3D.new()
	var ig := _impact_graph("voice", "impact_speed")
	ig.add_input("impact_mass", "float", "on_play")
	ig.set_input_property("impact_mass", "max", 100.0)
	ip.stream = ig
	body.add_child(ip)
	var ie := WaveGraphImpactEmitter.new()
	body.add_child(ie)
	add_child(body)
	await get_tree().physics_frame
	check("impact emitter finds the player and sets up contacts", ie.player == ip and body.contact_monitor and ip.max_polyphony >= 4)
	check("impact emitter fires", ie.fire_impact(3.0))
	check("impact emitter cooldown", not ie.fire_impact(3.0))
	check("impact emitter ignores slow contacts", not ie.fire_impact(0.1))
	check("impact emitter sets parameters", is_equal_approx(float(ip.get("parameters/impact_mass")), 2.0) and is_equal_approx(float(ip.get("parameters/impact_speed")), 3.0))
	ip.stop()
	body.queue_free()
	player.queue_free()
	await wait_seconds(0.2) # let the audio server release the stopped voices
