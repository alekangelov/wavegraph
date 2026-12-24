extends WGTest
## "Fix it while playing": the player presses the flag key (or the game calls
## WaveGraph.flag_moment(note)) when something sounds wrong, and Live Link
## sends the last seconds to WaveGraph Studio: the sounds that were audible
## with their inputs, object, position, clip and random seed, and a capture of
## that window which render_capture() replays. Checks both ways to flag, the
## flag_watch / flag_moment ops, flags kept until a client asks, posted
## sounds, player sounds, states and music, repeatable replays, and a record
## that stays bounded under a flood of parameter writes.

const TONE := "user://step63_tone.wavegraph"
const PLAYER := "user://step63_player.wavegraph"
const MUSIC := "user://step63_music.wavemusic"

var peer := StreamPeerTCP.new()
var inbox := PackedByteArray()
var next_id := 0
var pushed: Array[Dictionary] = []
var flag_key := KEY_F8
var reached := {} # a script error ends a function early, without failing a check


func _ready() -> void:
	test_name = "STEP63"
	await _run()
	check("the test got to its end", reached.has("run") and reached.has("flag"), str(reached.keys()))
	WaveGraphStates.reset()
	for p in [TONE, PLAYER, MUSIC]:
		DirAccess.remove_absolute(p)
	finish()


func _run() -> void:
	var port := WaveGraph.get_live_link_port()
	check("listening", port > 0, str(port))
	if port <= 0:
		return
	var tone := _tone(TONE, 330.0)
	var player_graph := _tone(PLAYER, 550.0)
	var m := WaveGraphMusic.new()
	m.add_segment("a", 2)
	m.add_stem("a", "main", "res://tests/fixtures/music/level_a.wav")
	m.add_state("calm")
	m.add_to_playlist("calm", "a")
	m.initial_state = "calm"
	check("music saves", ResourceSaver.save(m, MUSIC) == OK)
	var music := AudioStreamPlayer.new()
	music.stream = load(MUSIC)
	add_child(music)
	music.play()

	# A posted sound on a moving object, and one on a player.
	var ears := Camera3D.new()
	add_child(ears)
	ears.make_current()
	var car := Node3D.new()
	car.name = "Car"
	add_child(car)
	car.position = Vector3(3, 0, 0)
	WaveGraphStates.set_state("weather", "storm")
	WaveGraphStates.set_global_parameter("danger", 0.25)
	var h := WaveGraphServer.post(tone, car, {"level": 0.5})
	check("posted", h > 0)
	var player := AudioStreamPlayer.new()
	player.stream = player_graph
	add_child(player)
	player.set("parameters/level", 0.7)
	player.play()
	for i in 20:
		car.position.x += 0.1
		await wait_seconds(0.02)
	WaveGraphServer.set_parameter(h, "level", 0.9)
	WaveGraphServer.fire(h, "ping")
	player.set("parameters/level", 0.6)
	WaveGraphStates.set_state("weather", "calm")
	await wait_seconds(0.4)

	# Nobody listens yet: the flag waits.
	var id := WaveGraph.flag_moment("too loud")
	check("flag_moment returns a number", id > 0, str(id))
	peer.connect_to_host("127.0.0.1", port)
	var hello := await _read()
	check("hello says flags work", int(hello.get("flags", 0)) == 1, str(hello))
	var r := await _request({"op": "flag_watch", "version": 1})
	check("flag_watch", r.get("ok") == true and int(r.get("version", 0)) == 1 and r.get("recording") == true, str(r).left(300))
	# Godot's editor stops a game on F8, so one run from there listens for F9.
	check("flag_watch names the key", r.get("key") == ("F9" if EngineDebugger.is_active() else "F8"), str(r.get("key")))
	flag_key = OS.find_keycode_from_string(r.get("key", "F8"))
	var waiting := await _pushed()
	check("the waiting flag follows", int(waiting.get("id", 0)) == id)
	if waiting.is_empty():
		return
	_check_flag(waiting)
	r = await _request({"op": "flag_watch", "version": 1})
	await wait_seconds(0.1)
	peer.poll()
	check("it is handed over once", r.get("flags", [1]).is_empty() and pushed.is_empty() and peer.get_available_bytes() == 0)

	# The key.
	_key(true)
	var f := await _pushed()
	check("the key flags", f.get("source") == "key", str(f).left(200))
	await wait_seconds(0.1)
	peer.poll()
	check("held down it flags once", peer.get_available_bytes() == 0 and pushed.is_empty())
	_key(false)

	# Studio asks.
	r = await _request({"op": "flag_moment", "note": "from Studio"})
	check("flag_moment op", r.get("ok") == true and int(r.get("flag_id", 0)) > id, str(r))
	f = await _pushed()
	check("it is pushed too", f.get("note") == "from Studio" and f.get("source") == "studio")

	# Stopped sounds stay in the list, marked, and are cut where they were cut.
	player.stop()
	WaveGraphServer.stop(h, 0.02)
	await wait_seconds(0.4)
	WaveGraph.flag_moment()
	f = await _pushed()
	var playing := 0
	for v in f.get("voices", []):
		playing += int(v.playing)
	check("stopped sounds are listed as ended", f.get("voices", []).size() == 2 and playing == 0, str(playing))

	# Far more writes than the record holds: it stays bounded and still works.
	h = WaveGraphServer.post(tone, car, {"level": 0.5})
	await wait_seconds(0.1)
	var before := OS.get_static_memory_usage()
	for i in 60000:
		WaveGraphServer.set_parameter(h, "level", 0.5 + 0.4 * (i % 2))
	var grown := OS.get_static_memory_usage() - before
	check("a flood of writes stays bounded", grown < 24 << 20, "%d bytes" % grown)
	WaveGraphServer.set_parameter(h, "level", 0.33)
	await _settle()
	var t0 := Time.get_ticks_usec()
	WaveGraph.flag_moment()
	var took := (Time.get_ticks_usec() - t0) / 1000.0
	check_time("a full record hardly stops the frame", took, 20.0, "%.2f ms" % took)
	f = await _pushed()
	var last := {}
	for v in f.get("voices", []):
		if v.playing:
			last = v
	check("the last value survives the flood", absf(float(last.get("inputs", {}).get("level", 0)) - 0.33) < 0.001, str(last.get("inputs")))
	check("at most the ring's events", f.recording.events.size() < 20000, str(f.recording.events.size()))
	var replay: Dictionary = WaveGraph.render_capture(f.recording, {"tail": 0.0})
	check("the flooded window replays", replay.get("ok") == true, str(replay.get("warnings")))

	WaveGraphServer.stop(h, 0.0)
	music.stop()
	music.queue_free()
	player.queue_free()
	car.queue_free()
	await _settle()
	peer.disconnect_from_host()
	reached["run"] = true


func _check_flag(f: Dictionary) -> void:
	check("note and source", f.get("note") == "too loud" and f.get("source") == "game")
	var by_graph := {}
	for v in f.get("voices", []):
		by_graph[v.graph] = v
	check("both sounds are listed", by_graph.has(TONE) and by_graph.has(PLAYER), str(by_graph.keys()))
	if by_graph.size() < 2:
		return
	var posted: Dictionary = by_graph[TONE]
	var played: Dictionary = by_graph[PLAYER]
	check("posted: object and position", str(posted.get("object")).contains("Car") and absf(float(posted.get("position", [0])[0]) - 5.0) < 0.2, "%s %s" % [posted.get("object"), posted.get("position")])
	check("posted: inputs then and now", is_equal_approx(posted.inputs_start.level, 0.5) and is_equal_approx(posted.inputs.level, 0.9), "%s %s" % [posted.inputs_start, posted.inputs])
	check("player: inputs then and now", is_equal_approx(played.inputs_start.level, 0.7) and is_equal_approx(played.inputs.level, 0.6), "%s %s" % [played.inputs_start, played.inputs])
	check("both sound", posted.playing and played.playing and float(played.loudness_db) > -40.0, "%s %s" % [posted.loudness_db, played.loudness_db])
	check("the state at that moment", f.states.get("weather") == "calm", str(f.states))
	check("the music at that moment", f.musics.size() == 1 and f.musics[0].music == MUSIC, str(f.musics))
	if not posted.exact:
		print("STEP63 note: not exact: ", posted.why)

	var c: Dictionary = f.recording
	check("a format 2 capture", c.format == "wavegraph_capture" and int(c.version) == 2)
	check("documents travel with it", c.graphs.has(TONE) and c.graphs.has(PLAYER) and c.musics.has(MUSIC))
	var kinds := {}
	var states := []
	var last := -1.0
	var ordered := true
	for e in c.events:
		kinds[e.kind] = kinds.get(e.kind, 0) + 1
		ordered = ordered and float(e.t) >= last
		last = e.t
		if e.kind == "state":
			states.append(e.value)
	check("events in time order", ordered)
	check("every event has its time, frame and kind", c.events.all(func(e): return e.has("t") and e.has("frame") and e.has("kind")))
	check("every kind of event", kinds.get("post", 0) == 2 and kinds.get("set", 0) == 2 and kinds.get("fire", 0) == 1 and kinds.get("transform", 0) > 3 and kinds.has("music_play"), str(kinds))
	check("the state change is in it", "calm" in states, str(states))

	var a: Dictionary = WaveGraph.render_capture(c, {"tail": 0.0})
	var b: Dictionary = WaveGraph.render_capture(c, {"tail": 0.0})
	check("the window replays", a.get("ok") == true and int(a.get("voices", 0)) == 2, str(a.get("warnings")))
	check("twice the same", a.get("hash") == b.get("hash"), str(a.get("hash")))
	var peak := 0.0
	for s in a.get("samples", PackedVector2Array()):
		peak = maxf(peak, absf(s.x))
	check("and it is heard", peak > 0.05, str(peak))
	reached["flag"] = true


func _tone(path: String, freq: float) -> WaveGraph:
	var g := WaveGraph.new()
	g.add_input("level", "float", "continuous")
	g.add_input("ping", "trigger", "continuous")
	g.set_input_property("level", "default", 1.0)
	var ids := []
	for n in [["on_play", {}], ["oscillator", {"frequency": freq, "level": 0.4}], ["input", {"input": "level"}], ["gain", {}], ["output", {"hold": true}], ["input", {"input": "ping"}]]:
		var id := g.add_node(n[0], Vector2(ids.size() * 200, 0))
		for k in n[1]:
			g.set_node_property(id, k, n[1][k])
		ids.append(id)
	for w in [[0, "fire", 1, "play"], [1, "audio", 3, "audio"], [2, "value", 3, "gain"], [3, "audio", 4, "audio"], [5, "value", 1, "play"]]:
		var err := g.connect_pins(ids[w[0]], w[1], ids[w[2]], w[3])
		assert(err == "", err)
	check("%s saves" % path, ResourceSaver.save(g, path) == OK)
	return ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_REPLACE)


## A timer counts the frame it starts in: after a long one (a replay, the
## flood) it would end at once.
func _settle() -> void:
	for i in 3:
		await get_tree().process_frame
	await wait_seconds(0.4)


func _key(down: bool) -> void:
	var e := InputEventKey.new()
	e.keycode = flag_key
	e.physical_keycode = flag_key
	e.pressed = down
	Input.parse_input_event(e)
	Input.flush_buffered_events()


## The next flag the game pushes.
func _pushed() -> Dictionary:
	if pushed.is_empty():
		await _read()
	return pushed.pop_front() if not pushed.is_empty() else {}


func _request(msg: Dictionary) -> Dictionary:
	next_id += 1
	msg["id"] = next_id
	peer.put_data((JSON.stringify(msg) + "\n").to_utf8_buffer())
	while true:
		var m := await _read()
		if m.is_empty() or int(m.get("id", -1)) == next_id:
			return m
	return {}


func _read() -> Dictionary:
	var deadline := Time.get_ticks_msec() + 5000
	while Time.get_ticks_msec() < deadline:
		peer.poll()
		var n := peer.get_available_bytes()
		if n > 0:
			inbox.append_array(peer.get_data(n)[1])
		var nl := inbox.find(10)
		if nl >= 0:
			var parsed = JSON.parse_string(inbox.slice(0, nl).get_string_from_utf8())
			inbox = inbox.slice(nl + 1)
			var m: Dictionary = parsed if parsed is Dictionary else {}
			if m.get("type") == "flag":
				pushed.append(m.flag)
			return m
		await get_tree().process_frame
	check("message within 5 s", false)
	return {}
