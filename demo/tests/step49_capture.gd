extends WGTest
## Captures and replay: WaveGraph.live_record_start() / live_record_stop()
## record a game session (graph plays, input writes and fires, sounds posted
## on objects with their parameters and settings, object and listener
## movement, global state and parameter changes, music commands) with the
## states in force when it started and the text of every graph and music it
## touched. WaveGraph.render_capture() replays it offline, bit for bit: two
## replays, and a replay of the capture after a JSON round trip, hash and
## sample the same; a one-graph capture renders exactly what render_voice()
## renders; an edited graph (A/B) changes the hash; the process's global
## states come back after a replay. Writes user://step49.wgcap.json and
## prints its hash ("STEP49 HASH"), so `wgtool replay` can check the same
## capture outside Godot.

const LEVEL_A := "res://tests/fixtures/music/level_a.wav" # 4 s of 0.25
const LEVEL_B := "res://tests/fixtures/music/level_b.wav" # 4 s of 0.5
const TONE_PATH := "user://step49_tone.wavegraph"
const PLAYER_PATH := "user://step49_player.wavegraph"
const MUSIC_PATH := "user://step49_music.wavemusic"

var rate := 48000.0
var tone: WaveGraph
var player_graph: WaveGraph
var music: WaveGraphMusic
var capture: Dictionary


func _ready() -> void:
	test_name = "STEP49"
	rate = AudioServer.get_mix_rate()
	WaveGraphServer.set_output_enabled(false)
	WaveGraphServer.set_auto_update(false)
	_make_documents()
	await _record()
	_replay()
	_round_trip()
	_matches_render_voice()
	_ab_and_options()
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


## A tone with a "level" parameter, a "ping" trigger and a Global Parameter
## on its pitch, so global changes are heard.
func _tone_graph(freq: float) -> WaveGraph:
	var g := _make([["on_play", {}], ["oscillator", {"frequency": freq, "level": 0.4}], ["input", {"input": "level"}],
		["gain", {}], ["output", {"hold": true}], ["input", {"input": "ping"}]],
		[[0, "fire", 1, "play"], [1, "audio", 3, "audio"], [2, "value", 3, "gain"], [3, "audio", 4, "audio"], [5, "value", 1, "play"]],
		[["level", "float"], ["ping", "trigger"]])
	g.set_input_property("level", "default", 1.0)
	g.set_input_property("level", "max", 4.0)
	return g


func _saved(g: Resource, path: String) -> Resource:
	check("%s saves" % path, ResourceSaver.save(g, path) == OK)
	return ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_REPLACE)


func _make_documents() -> void:
	tone = _saved(_tone_graph(330.0), TONE_PATH) as WaveGraph
	player_graph = _saved(_tone_graph(550.0), PLAYER_PATH) as WaveGraph
	check("graphs compile", tone != null and tone.compile() and player_graph != null and player_graph.compile())
	var m := WaveGraphMusic.new()
	m.add_segment("a", 2)
	m.add_stem("a", "main", LEVEL_A)
	m.add_segment("b", 2)
	m.add_stem("b", "main", LEVEL_B)
	m.add_state("calm")
	m.add_to_playlist("calm", "a")
	m.add_state("action")
	m.add_to_playlist("action", "b")
	m.add_stinger("hit", LEVEL_B)
	m.initial_state = "calm"
	music = _saved(m, MUSIC_PATH) as WaveGraphMusic
	check("music compiles", music != null and music.compile())


func _record() -> void:
	WaveGraph.set_state("t49_mode", "calm")
	WaveGraph.set_global_parameter("t49_amount", 0.25)
	check("recording starts in a debug build", WaveGraph.live_record_start(4096) == OK and WaveGraph.live_is_recording())
	var node := Node3D.new()
	add_child(node)
	node.global_position = Vector3(3, 0, 0)
	var h := WaveGraphServer.post(tone, node, {"level": 0.5})
	check("a sound posted on an object", h > 0)
	WaveGraphServer.update(1.0 / 60.0)
	var pb := player_graph.instantiate_playback()
	pb.start(0.0)
	await get_tree().process_frame
	node.global_position = Vector3(-4, 0, -1)
	WaveGraphServer.update(1.0 / 60.0)
	WaveGraphServer.set_parameter(h, "level", 0.8)
	WaveGraphServer.fire(h, "ping")
	player_graph.fire("ping")
	await get_tree().process_frame
	WaveGraph.set_state("t49_mode", "action")
	WaveGraph.set_global_parameter("t49_amount", 0.75)
	var mpb := music.instantiate_playback()
	mpb.start(0.0)
	mpb.set_state("action")
	mpb.play_stinger("hit")
	await get_tree().process_frame
	node.global_position = Vector3(0, 0, -6)
	WaveGraphServer.update(1.0 / 60.0)
	WaveGraphServer.stop(h, 0.05)
	await get_tree().process_frame
	capture = WaveGraph.live_record_stop()
	pb.stop()
	mpb.stop()
	node.queue_free()

	check("the capture is format 2 with the output rate", capture.get("version") == 2 and is_equal_approx(float(capture.get("rate", 0.0)), rate), str(capture.get("version")))
	var kinds := {}
	var frames_sorted := true
	var last := -1
	for e in capture.events:
		kinds[e.kind] = kinds.get(e.kind, 0) + 1
		frames_sorted = frames_sorted and int(e.frame) >= last
		last = int(e.frame)
	for k in ["post", "transform", "listener", "set", "fire", "play", "state", "global", "music_play", "music_state", "stinger", "stop"]:
		check("it recorded a %s event" % k, kinds.has(k), str(kinds))
	check("events carry frames, in order", frames_sorted)
	var post: Dictionary = capture.events.filter(func(e: Dictionary) -> bool: return e.kind == "post")[0]
	check("the post names its graph, voice and object, with its parameters and settings", post.graph == TONE_PATH and int(post.voice) > 0 and post.has("object") and is_equal_approx(float(post.params.level), 0.5) and post.settings.has("attenuation"), str(post))
	var moves: Array = capture.events.filter(func(e: Dictionary) -> bool: return e.kind == "transform")
	check("object moves are recorded, once per move", moves.size() == 3 and Vector3(moves[1].position[0], moves[1].position[1], moves[1].position[2]).is_equal_approx(Vector3(-4, 0, -1)), str(moves))
	var writes: Array = capture.events.filter(func(e: Dictionary) -> bool: return e.kind == "set" and e.get("voice", 0) == post.voice)
	check("a write to a posted sound names its voice", writes.size() == 1 and is_equal_approx(float(writes[0].value), 0.8), str(writes))
	check("the states in force at the start are kept", capture.states.get("t49_mode") == "calm" and is_equal_approx(float(capture.globals.get("t49_amount", -1.0)), 0.25), str(capture.states))
	check("the documents are in the capture", capture.graphs.has(TONE_PATH) and capture.graphs.has(PLAYER_PATH) and capture.musics.has(MUSIC_PATH))
	check("the states file is in the capture", String(capture.get("states_file", "")).contains("t49_mode"))


func _replay() -> void:
	WaveGraph.set_state("t49_mode", "calm")
	var a := WaveGraph.render_capture(capture)
	var b := WaveGraph.render_capture(capture)
	check("a capture replays", a.ok and a.samples.size() > 0 and a.frames == a.samples.size(), str(a.get("error", "")) + " " + str(a.get("warnings", [])))
	check("every event reached the replay", int(a.applied) == capture.events.size(), "%d of %d" % [a.applied, capture.events.size()])
	check("posts, plays and the music started", int(a.voices) == 2 and int(a.musics) == 1, "%d voices, %d music" % [a.voices, a.musics])
	check("two replays hash the same", a.hash == b.hash and String(a.hash).length() == 16, "%s %s" % [a.hash, b.hash])
	check("and are the same samples", a.samples == b.samples)
	var peak := 0.0
	for f in a.samples:
		peak = maxf(peak, absf(f.x))
	check("the replay is audible", peak > 0.05, "peak %.3f" % peak)
	check("the process's states come back after a replay", WaveGraph.get_state("t49_mode") == "calm" and is_equal_approx(WaveGraph.get_global_parameter("t49_amount"), 0.75))
	WaveGraph.set_state("t49_mode", "action")
	var c := WaveGraph.render_capture(capture)
	check("a replay doesn't depend on the states the process is in", c.hash == a.hash, "%s %s" % [c.hash, a.hash])
	print("STEP49 HASH %s frames %d" % [a.hash, a.frames])


func _round_trip() -> void:
	var text := JSON.stringify(capture, "\t", true, true)
	var f := FileAccess.open("user://step49.wgcap.json", FileAccess.WRITE)
	f.store_string(text)
	f.close()
	var back: Variant = JSON.parse_string(FileAccess.get_file_as_string("user://step49.wgcap.json"))
	check("the capture survives a JSON file round trip", back is Dictionary)
	var a := WaveGraph.render_capture(capture)
	var b := WaveGraph.render_capture(back)
	check("and replays to the same hash", a.hash == b.hash, "%s %s" % [a.hash, b.hash])
	print("STEP49 FILE %s" % ProjectSettings.globalize_path("user://step49.wgcap.json"))


func _matches_render_voice() -> void:
	var n := 12000
	var cap := {
		"version": 2, "rate": rate, "seed": 1, "graphs": {TONE_PATH: tone.to_text()},
		"events": [
			{"frame": 0, "kind": "play", "graph": TONE_PATH},
			{"frame": 1000, "kind": "set", "graph": TONE_PATH, "input": "level", "value": 2.0},
			{"frame": 3000, "kind": "fire", "graph": TONE_PATH, "input": "ping", "value": true},
			{"frame": 7777, "kind": "set", "graph": TONE_PATH, "input": "level", "value": 0.5},
		],
	}
	var r := WaveGraph.render_capture(cap, {"max_frames": n})
	var v := tone.render_voice({}, n, [{"frame": 1000, "input": "level", "value": 2.0}, {"frame": 3000, "input": "ping", "value": true}, {"frame": 7777, "input": "level", "value": 0.5}], 1)
	var diff := 0
	for i in mini(r.samples.size(), v.size()):
		if r.samples[i] != v[i]:
			diff += 1
	check("a one-graph capture renders exactly what render_voice renders", r.ok and r.samples.size() == n and v.size() == n and diff == 0, "%d of %d frames differ" % [diff, n])


func _ab_and_options() -> void:
	var edited := _tone_graph(330.0)
	edited.set_input_property("level", "default", 1.0)
	var gain_text := edited.to_text().replace("\"level\": 0.4", "\"level\": 0.2")
	var a := WaveGraph.render_capture(capture)
	var same := WaveGraph.render_capture(capture, {"graphs": {TONE_PATH: capture.graphs[TONE_PATH]}})
	var b := WaveGraph.render_capture(capture, {"graphs": {TONE_PATH: gain_text}})
	check("B with the captured text is A", same.hash == a.hash)
	check("B through an edited graph differs", b.ok and b.hash != a.hash, "%s %s" % [a.hash, b.hash])
	var only := WaveGraph.render_capture(capture, {"only": [PLAYER_PATH]})
	check("only: renders one graph's voices (and the music)", only.ok and int(only.voices) == 1, str(only.voices))
	var short := WaveGraph.render_capture(capture, {"max_frames": 256})
	check("max_frames cuts the render", short.ok and short.samples.size() == 256)
	var bad := WaveGraph.render_capture({"events": "nope"})
	check("a malformed capture is refused with a reason", not bad.ok and String(bad.get("error", "")) != "", str(bad))
