extends WGTest
## Live Link over TCP: a debug game listens (before any graph plays), speaks
## first with a hello, and answers newline-delimited JSON requests: update
## (patched / pending / refused), revert, graphs, stats, inspect and
## record_start / record_stop. The test is its own client (StreamPeerTCP).

const SRC := "res://footsteps.wavegraph"
const LOADED := "user://live_tcp_loaded.wavegraph"
const LATER := "user://live_tcp_later.wavegraph"

var peer := StreamPeerTCP.new()
var inbox := ""
var next_id := 0


func _ready() -> void:
	test_name = "STEP41"
	await _run()
	finish()


func _run() -> void:
	var port := WaveGraph.get_live_link_port()
	check("listening at startup, before any graph played", port >= 9871 and port < 9881, str(port))
	if port <= 0:
		return

	var original := FileAccess.get_file_as_string(SRC)
	_write(LOADED, original)
	_write(LATER, original)
	var g: WaveGraph = load(LOADED)
	check("graph loaded", g != null)

	peer.connect_to_host("127.0.0.1", port)
	var hello := await _read()
	check("hello first", hello.get("type") == "hello", str(hello))
	check("hello protocol", int(hello.get("protocol", 0)) == 1)
	check("hello project", hello.get("project") == ProjectSettings.get_setting("application/config/name"))
	check("hello pid", int(hello.get("pid", 0)) == OS.get_process_id())
	check("hello build", hello.get("build") == "debug")

	var r := await _request({"op": "hello", "protocol": 1, "client": "step41"})
	check("handshake ok", r.get("ok") == true and r.get("compatible") == true, str(r))
	check("ids come back as integers", typeof(r.get("id")) == TYPE_INT or float(r.get("id")) == float(next_id))
	r = await _request({"op": "hello", "protocol": 99})
	check("version mismatch refused", r.get("ok") == false and r.get("compatible") == false and str(r.get("error")).contains("protocol"), str(r))

	r = await _request({"op": "graphs"})
	check("graphs lists the loaded graph", LOADED in r.get("graphs", []), str(r.get("graphs")))

	# A patch for a loaded graph: the cached resource takes it at once.
	var edited := WaveGraph.new()
	edited.from_text(original)
	edited.random_seed = 4242
	r = await _request({"op": "update", "path": LOADED, "text": edited.to_text()})
	check("update patched", r.get("state") == "patched" and r.get("ok") == true, str(r))
	check("loaded graph took the patch", g.random_seed == 4242, str(g.random_seed))

	# Text that doesn't parse is refused and the game keeps its graph.
	r = await _request({"op": "update", "path": LOADED, "text": "{ not a graph"})
	check("bad text refused", r.get("state") == "refused" and r.get("ok") == false, str(r))
	check("refused patch left the graph alone", g.random_seed == 4242)

	# A graph the game hasn't loaded yet keeps the patch until it loads.
	edited.random_seed = 777
	r = await _request({"op": "update", "path": LATER, "text": edited.to_text()})
	check("update pending", r.get("state") == "pending", str(r))
	var later: WaveGraph = load(LATER)
	check("pending patch applies on load", later != null and later.random_seed == 777, str(later.random_seed if later else -1))
	r = await _request({"op": "graphs"})
	var patches: Dictionary = r.get("patches", {})
	check("patch states", patches.get(LOADED) == "patched" and patches.get(LATER) == "patched", str(patches))

	# Stats: mixer, voice registry, graphs; node costs once inspection is on.
	var player := AudioStreamPlayer.new()
	player.stream = g
	add_child(player)
	r = await _request({"op": "inspect", "path": LOADED, "enabled": true})
	check("inspect on", r.get("ok") == true and r.get("inspect") == true, str(r))
	r = await _request({"op": "record_start", "max_events": 256})
	check("record_start", r.get("ok") == true, str(r))
	player.set("parameters/surface", 1)
	player.play()
	await wait_seconds(0.4)
	r = await _request({"op": "stats"})
	var stats: Dictionary = r.get("stats", {})
	for key in ["time", "mix", "voices", "virtual_voices", "categories", "voice_list", "graphs", "master_peak_db", "memory_static"]:
		check("stats has " + key, stats.has(key))
	check("stats mix stats", stats.get("mix", {}).has("seconds_total"))
	var gs: Dictionary = stats.get("graphs", {}).get(LOADED, {})
	check("stats per graph voices", gs.get("voices", []).size() >= 1, str(gs.get("voices")))
	check("stats per graph node costs", gs.get("node_costs", {}).size() > 0, str(gs.get("node_costs")))
	r = await _request({"op": "record_stop"})
	var rec: Dictionary = r.get("recording", {})
	var kinds := []
	for e in rec.get("events", []):
		if e.get("graph") == LOADED:
			kinds.append(e.get("kind"))
	check("recording has the play", "play" in kinds, str(kinds))
	check("recording has the parameter write", "set" in kinds, str(kinds))
	player.stop()
	player.queue_free() # nothing keeps the playback (and its graph) alive at exit
	await get_tree().process_frame

	# Revert: patches dropped, loaded graphs reload their files.
	r = await _request({"op": "revert"})
	check("revert lists both", r.get("reverted", []).size() == 2, str(r))
	var from_file := WaveGraph.new()
	from_file.from_text(original)
	check("revert restored the file's document", g.to_text() == from_file.to_text(), str(g.random_seed))
	r = await _request({"op": "graphs"})
	check("no patches after revert", r.get("patches", {}).is_empty())

	r = await _request({"op": "frobnicate"})
	check("unknown op", r.get("ok") == false, str(r))
	peer.put_data("not json\n".to_utf8_buffer())
	r = await _read()
	check("garbage answered with an error", r.get("ok") == false, str(r))

	# The same handler in-process.
	r = WaveGraph.live_request({"op": "graphs"})
	check("live_request in-process", r.get("ok") == true and LOADED in r.get("graphs", []))

	# Bigger than one TCP segment: a long document arrives whole.
	var big := WaveGraph.new()
	big.from_text(original)
	for i in 300:
		big.add_node("gain", Vector2(i * 10, 900))
	r = await _request({"op": "update", "path": LOADED, "text": big.to_text()})
	check("large update patched", r.get("state") == "patched", str(r))
	check("large update reached the graph", g.get_node_ids().size() == big.get_node_ids().size())
	await _request({"op": "revert", "path": LOADED})

	peer.disconnect_from_host()
	DirAccess.remove_absolute(LOADED)
	DirAccess.remove_absolute(LATER)


func _write(path: String, text: String) -> void:
	var f := FileAccess.open(path, FileAccess.WRITE)
	f.store_string(text)
	f.close()


func _request(msg: Dictionary) -> Dictionary:
	next_id += 1
	msg["id"] = next_id
	peer.put_data((JSON.stringify(msg) + "\n").to_utf8_buffer())
	while true:
		var m := await _read()
		if m.is_empty() or int(m.get("id", -1)) == next_id:
			return m
	return {}


## The next message (the server answers on its next frame).
func _read() -> Dictionary:
	var deadline := Time.get_ticks_msec() + 5000
	while Time.get_ticks_msec() < deadline:
		peer.poll()
		var n := peer.get_available_bytes()
		if n > 0:
			inbox += peer.get_utf8_string(n)
		var nl := inbox.find("\n")
		if nl >= 0:
			var line := inbox.substr(0, nl)
			inbox = inbox.substr(nl + 1)
			var parsed = JSON.parse_string(line)
			return parsed if parsed is Dictionary else {}
		await get_tree().process_frame
	check("message within 5 s", false)
	return {}
