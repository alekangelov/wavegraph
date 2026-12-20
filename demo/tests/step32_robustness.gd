extends WGTest
## 2.0.1 robustness fixes: each section is the regression check for one
## audit finding (see CHANGELOG 2.0.1). Sub-graph recompiles, forward-compatible
## files, SDK pin type checks, the clip cache, undo of a pin rename across
## graphs, node pack catalog rebuilds, graph-wide fires after a recompile,
## id limits, clip setting limits, sub-graph cycles and nesting, dependencies
## and duplicate sub-graph pins.

const TONE := "res://tests/fixtures/tone_loop_317hz.wav"
const CLICK := "res://tests/fixtures/click_2ms.wav"
const DIR := "user://step32/"
var rate := 44100.0


func _ready() -> void:
	test_name = "STEP32"
	rate = AudioServer.get_mix_rate()
	DirAccess.make_dir_recursive_absolute(DIR)
	_subgraph_recompile()
	_forward_compat()
	_sdk_pack()
	_clip_cache()
	await _pin_rename()
	_fire_after_recompile()
	_id_limits()
	_clip_settings_limits()
	_cycles_and_nesting()
	_dependencies()
	_duplicate_pins()
	finish()


# --- helpers -----------------------------------------------------------------

func _graph(nodes: Array, wires: Array) -> WaveGraph:
	var g := WaveGraph.new()
	var ids := []
	for n in nodes:
		var id := g.add_node(n[0], Vector2(0, ids.size() * 100))
		for k in n[1]:
			g.set_node_property(id, k, n[1][k])
		ids.append(id)
	for w in wires:
		var err := g.connect_pins(ids[w[0]], w[1], ids[w[2]], w[3])
		assert(err == "", "%s: %s" % [w, err])
	return g


func _save(g: WaveGraph, path: String) -> WaveGraph:
	ResourceSaver.save(g, path)
	return ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_REPLACE)


func _mentions(g: WaveGraph, text: String) -> bool:
	return g.get_diagnostics().any(func(d: Dictionary) -> bool: return String(d.message).contains(text))


func _has_static(method: String) -> bool:
	return ClassDB.class_has_method("WaveGraph", method)


## A sub-graph: Sub-graph Input (audio) -> Gain -> Sub-graph Output.
func _passthrough(gains: int, out_name := "audio") -> WaveGraph:
	var nodes := [["pin_in", {"name": "audio", "type": "audio"}]]
	var wires := []
	for i in gains:
		nodes.append(["gain", {}])
		wires.append([i, "value" if i == 0 else "audio", i + 1, "audio"])
	nodes.append(["pin_out", {"name": out_name, "type": "audio"}])
	wires.append([gains, "audio", gains + 1, "value"])
	return _graph(nodes, wires)


# --- 1: parents recompile when a sub-graph changes ---------------------------

func _subgraph_recompile() -> void:
	var sub := _graph([["on_play", {}], ["oscillator", {"frequency": 440.0, "level": 0.5}], ["gain", {"gain": 1.0}], ["pin_out", {"name": "audio", "type": "audio"}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, "audio", 3, "value"]])
	var gain_id: int = sub.get_node_ids()[2]
	var path := DIR + "sub_gain.wavegraph"
	var loaded := _save(sub, path)
	var parent := _graph([["subgraph", {"graph": path}], ["output", {}]], [[0, "audio", 1, "audio"]])
	var before := WGTest.peak(parent.render_voice({}, 4000))
	var revision := parent.get_revision()
	loaded.set_node_property(gain_id, "gain", 0.0)
	var after := WGTest.peak(parent.render_voice({}, 4000))
	check("1: a parent plays a sub-graph edit without compile()", before > 0.3 and after < 0.001, "peak %.3f -> %.4f" % [before, after])
	check("1: and its revision changes (the editor preview restarts)", parent.get_revision() != revision)
	# A live update replaces the sub-graph's whole document: the parent follows it too.
	var quieter := _graph([["on_play", {}], ["oscillator", {"frequency": 440.0, "level": 0.25}], ["pin_out", {"name": "audio", "type": "audio"}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "value"]])
	loaded.from_text(quieter.to_text())
	var replaced := WGTest.peak(parent.render_voice({}, 4000))
	check("1: a replaced sub-graph document is picked up", absf(replaced - 0.25) < 0.05, "peak %.3f" % replaced)


# --- 2: forward-compatible files ---------------------------------------------

func _forward_compat() -> void:
	var text := """{"format": "wavegraph", "format_version": 2, "next_id": 9, "seed": 0,
		"future_key": {"a": 1},
		"inputs": [{"id": 1, "name": "aim", "type": "vector", "mode": "continuous", "default": 0, "min": -2, "max": 2, "smoothing_ms": 7, "options": ["x", "y"], "dims": 3}],
		"nodes": [
			{"id": 2, "type": "on_play", "position": [0, 0], "properties": {}},
			{"id": 3, "type": "output", "position": [0, 0], "properties": {}},
			{"id": 3, "type": "gain", "position": [0, 0], "properties": {}},
			{"id": 0, "type": "gain", "position": [0, 0], "properties": {}},
			{"id": -4, "type": "mix", "position": [0, 0], "properties": {}}],
		"connections": [{"from": 2, "from_pin": "fire", "to": 3, "to_pin": "finish", "curve": 0.5}]}"""
	var g := WaveGraph.new()
	check("2: a format 2 file loads", g.from_text(text) == OK)
	var saved: Dictionary = JSON.parse_string(g.to_text())
	check("2: format_version stays 2 on save", int(saved.format_version) == 2, str(saved.format_version))
	var conn: Dictionary = saved.connections[0] if saved.connections.size() > 0 else {}
	check("2: unknown keys on connections are kept", conn.get("curve", null) == 0.5, str(conn))
	var input: Dictionary = saved.inputs[0]
	check("2: an unknown input type keeps min, max, smoothing and options",
		input.get("min") == -2.0 and input.get("max") == 2.0 and input.get("smoothing_ms") == 7.0 and input.get("options") == ["x", "y"] and input.get("dims") == 3.0, str(input))
	check("2: nodes with repeated or invalid ids are kept", g.get_node_ids().size() == 5, str(g.get_node_ids()))
	check("2: and a diagnostic says which", _mentions(g, "same id") and _mentions(g, "invalid id"), str(g.get_diagnostics()))
	var types := []
	for id in g.get_node_ids():
		types.append(g.get_node(id).type)
	types.sort()
	check("2: every node survives", types == ["gain", "gain", "mix", "on_play", "output"], str(types))


# --- 3 and 6: node packs ------------------------------------------------------

func _sdk_pack() -> void:
	if not _has_static("_sdk_test_pack"):
		check("3/6: the SDK self-test pack exists", false)
		return
	var catalog_before := WaveGraph.get_node_catalog().size()
	# A pack registering after the catalog was first read.
	var script := GDScript.new()
	script.source_code = "extends Object\nfunc get_wavegraph_pack() -> int:\n\treturn ClassDB.class_call_static(\"WaveGraph\", \"_sdk_test_pack\", \"address\")\n"
	script.reload()
	var holder := Object.new()
	holder.set_script(script)
	Engine.register_singleton("WaveGraphPackSelfTest", holder)
	var ids := {}
	for e: Dictionary in WaveGraph.get_node_catalog():
		ids[e.id] = e
	check("6: a pack registered after first use joins the catalog", ids.has("wg_selftest_pin_types") and WaveGraph.get_node_catalog().size() == catalog_before + 1)

	# 3: the host refuses pins of the wrong type (the node outputs 0.5 when every check held).
	var g := _graph([["wg_selftest_pin_types", {}], ["output", {}]], [[0, "audio", 1, "audio"]])
	check("3: a graph with the pack node compiles", g.compile(), str(g.get_diagnostics()))
	var p := WGTest.peak(g.render_voice({}, 2048))
	check("3: audio_out/audio_in/clip_in/fire on the wrong pin type return null or 0", absf(p - 0.5) < 0.001, "peak %.3f" % p)

	# 6: the catalog keeps its own copies of the pack's strings.
	ClassDB.class_call_static("WaveGraph", "_sdk_test_pack", "scribble")
	var entry: Dictionary = {}
	for e: Dictionary in WaveGraph.get_node_catalog():
		if e.id == "wg_selftest_pin_types":
			entry = e
	var packs := WaveGraph.get_node_packs().filter(func(d: Dictionary) -> bool: return d.name == "WaveGraph SDK self-test")
	check("6: catalog strings survive the pack's memory changing", entry.get("title", "") == "SDK Pin Type Check" and entry.outputs[0].label == "Pin" and packs.size() == 1, "%s %s" % [entry.get("title", ""), packs])
	ClassDB.class_call_static("WaveGraph", "_sdk_test_pack", "restore")
	Engine.unregister_singleton("WaveGraphPackSelfTest")
	var gone := not WaveGraph.get_node_catalog().any(func(e: Dictionary) -> bool: return e.id == "wg_selftest_pin_types")
	check("6: and leaves when the pack goes away", gone and WaveGraph.get_node_catalog().size() == catalog_before)
	check("6: a compiled program outlives the catalog it used", WGTest.peak(g.render_voice({}, 1024)) > 0.4)
	holder.free()


# --- 4: the clip cache --------------------------------------------------------

func _clip_cache() -> void:
	if not _has_static("clear_clip_cache") or not ClassDB.class_has_method("WaveGraph", "_get_clip_cache_size"):
		check("4: clear_clip_cache() exists", false)
		return
	var g := _graph([["on_play", {}], ["random_clip", {"sets": [{"clips": [TONE], "weights": [1.0]}]}], ["play_clip", {}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "clip", 2, "clip"], [1, "picked", 2, "play"], [2, "audio", 3, "audio"]])
	for i in 12:
		g.set_node_property(g.get_node_ids()[1], "clip_settings", {TONE: {"gain_db": -float(i)}})
		g.compile()
	check("4: dragging a clip setting doesn't pile up decoded copies", g.call("_get_clip_cache_size") <= 2, "%d entries" % g.call("_get_clip_cache_size"))
	g.set_node_property(g.get_node_ids()[1], "clip_settings", {})

	var wav: AudioStreamWAV = load(TONE)
	var original: AudioStreamWAV = wav.duplicate()
	var click_length := WaveGraph.get_clip_length(CLICK)
	var length_before := WaveGraph.get_clip_length(TONE)
	var frames_before := g.render_voice({}, int(rate * 4.0)).size()
	# A reimport changes the resource in place (here: the click's audio); the editor then clears the cache.
	_copy_wav(wav, load(CLICK))
	ClassDB.class_call_static("WaveGraph", "clear_clip_cache")
	var frames_after := g.render_voice({}, int(rate * 4.0)).size()
	var length_after := WaveGraph.get_clip_length(TONE)
	_copy_wav(wav, original)
	ClassDB.class_call_static("WaveGraph", "clear_clip_cache")
	check("4: after clear_clip_cache() a graph plays the reimported audio", frames_before > rate * 0.2 and frames_after < rate * 0.05, "%d -> %d frames" % [frames_before, frames_after])
	check("4: and the editor's clip helpers read it again", absf(length_after - click_length) < 0.001 and length_before > 0.2, "%.3f -> %.3f s" % [length_before, length_after])
	check("4: restored audio plays again", g.render_voice({}, int(rate * 4.0)).size() == frames_before)


func _copy_wav(dst: AudioStreamWAV, src: AudioStreamWAV) -> void:
	dst.format = src.format
	dst.mix_rate = src.mix_rate
	dst.stereo = src.stereo
	dst.loop_mode = src.loop_mode
	dst.loop_begin = src.loop_begin
	dst.loop_end = src.loop_end
	dst.data = src.data


# --- 5: undo of a pin rename reaches other graphs -----------------------------

func _pin_rename() -> void:
	var sub_path := DIR + "pins_sub.wavegraph"
	_save(_passthrough(1, "out"), sub_path)
	var source := [["on_play", {}], ["oscillator", {}], ["subgraph", {"graph": sub_path}], ["output", {}]]
	var wires := [[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, "out", 3, "audio"]]
	var a := _graph(source, wires)
	# The other graph names the same file another way.
	var b := _graph([["on_play", {}], ["oscillator", {}], ["subgraph", {"graph": DIR + "x/../pins_sub.wavegraph"}], ["output", {}]], wires)
	# And another one names it the same way.
	var c := _graph(source, wires)
	var a_sub: int = a.get_node_ids()[2]
	var b_sub: int = b.get_node_ids()[2]
	var c_sub: int = c.get_node_ids()[2]
	var wired := func(g: WaveGraph, id: int, pin: String) -> bool:
		return g.get_connections().any(func(c: Dictionary) -> bool: return c.to == id and c.to_pin == pin)
	# The renaming graph saves the file and follows; other open graphs follow
	# through update_subgraph_pin_references (what an editor calls on them).
	a.rename_subgraph_pin(a_sub, "audio", "signal")
	b.update_subgraph_pin_references(sub_path, "audio", "signal")
	check("5: a pin rename reaches a graph naming the file another way", wired.call(a, a_sub, "signal") and wired.call(b, b_sub, "signal"), str(b.get_connections()))
	a.rename_subgraph_pin(a_sub, "signal", "audio")
	b.update_subgraph_pin_references(sub_path, "signal", "audio")
	c.update_subgraph_pin_references(sub_path, "signal", "audio")
	check("5: renaming back reaches the other graphs too", wired.call(a, a_sub, "audio") and wired.call(b, b_sub, "audio") and wired.call(c, c_sub, "audio"), str(c.get_connections()))
	check("5: and they still compile", b.compile() and c.compile(), str(c.get_diagnostics()))
	await get_tree().process_frame


# --- 7: graph-wide fires after a recompile -------------------------------------

func _fire_after_recompile() -> void:
	var g := WaveGraph.new()
	g.add_input("hit", "trigger", "continuous")
	var input := g.add_node("input", Vector2.ZERO)
	g.set_node_property(input, "input", "hit")
	var osc := g.add_node("oscillator", Vector2.ZERO)
	var out := g.add_node("output", Vector2.ZERO)
	g.set_node_property(out, "hold", true)
	g.connect_pins(input, "value", osc, "play")
	g.connect_pins(osc, "audio", out, "audio")
	var pb := g.instantiate_playback()
	pb.start(0.0)
	var quiet := WGTest.peak(pb.mix_audio(1.0, 1024))
	g.compile() # an edit while the voice plays
	g.fire("hit")
	var heard := WGTest.peak(pb.mix_audio(1.0, 2048))
	check("7: a voice started before a recompile hears graph.fire()", quiet < 0.001 and heard > 0.1, "%.4f -> %.3f" % [quiet, heard])
	pb.stop()


# --- 8: id limits -------------------------------------------------------------

func _id_limits() -> void:
	var g := WaveGraph.new()
	g.from_text("""{"format": "wavegraph", "format_version": 1, "next_id": 1e30, "seed": 0, "inputs": [],
		"nodes": [{"id": 2147483647, "type": "on_play", "position": [0, 0], "properties": {}}, {"id": 5, "type": "output", "position": [0, 0], "properties": {}}],
		"connections": []}""")
	var id := g.add_node("gain", Vector2.ZERO)
	var ids := Array(g.get_node_ids())
	check("8: ids stay in 1..2147483646 (next_id 1e30, id 2^31-1)", id > 0 and ids.size() == 3 and ids.all(func(i: int) -> bool: return i >= 1 and i <= 2147483646), "new %d, ids %s" % [id, ids])
	var near := WaveGraph.new()
	near.from_text("""{"format": "wavegraph", "format_version": 1, "next_id": 2147483646, "seed": 0, "inputs": [],
		"nodes": [{"id": 2147483646, "type": "on_play", "position": [0, 0], "properties": {}}], "connections": []}""")
	var a := near.add_node("gain", Vector2.ZERO)
	var b := near.add_node("gain", Vector2.ZERO)
	check("8: at the top of the range, free ids are reused", a > 0 and b > 0 and a != b and a != 2147483646 and b != 2147483646, "%d %d" % [a, b])


# --- 9: clip setting limits -----------------------------------------------------

func _clip_settings_limits() -> void:
	var make := func(settings: Dictionary) -> WaveGraph:
		return _graph([["on_play", {}], ["random_clip", {"sets": [{"clips": [TONE], "weights": [1.0]}], "clip_settings": {TONE: settings}}], ["play_clip", {}], ["output", {}]],
			[[0, "fire", 1, "pick"], [1, "clip", 2, "clip"], [1, "picked", 2, "play"], [2, "audio", 3, "audio"]])
	var plain: PackedVector2Array = make.call({}).render_voice({}, int(rate * 10.0))
	var loud: PackedVector2Array = make.call({"gain_db": 1000.0}).render_voice({}, 4000)
	var lp := WGTest.peak(loud)
	check("9: gain_db is clamped to +48 dB", is_finite(lp) and lp <= WGTest.peak(plain) * 252.0, "peak %s" % lp)
	var nan_gain: PackedVector2Array = make.call({"gain_db": NAN}).render_voice({}, 4000)
	var np := WGTest.peak(nan_gain)
	check("9: a NaN setting is ignored", is_finite(np) and absf(np - WGTest.peak(plain)) < 0.01, "peak %s" % np)
	var far: PackedVector2Array = make.call({"end": 1e30, "fade_out": 1e30}).render_voice({}, int(rate * 10.0))
	check("9: a huge end time means the clip's end", absi(far.size() - plain.size()) < 600, "%d vs %d frames" % [far.size(), plain.size()])


# --- 10: sub-graph cycles, depth and size ---------------------------------------

func _cycles_and_nesting() -> void:
	# a -> b by path, b -> a by uid://: the cycle is caught at b, not after a second pass through a.
	var a_path := DIR + "cyc_a.wavegraph"
	var b_path := DIR + "cyc_b.wavegraph"
	var uid := ResourceUID.create_id()
	ResourceUID.add_id(uid, a_path)
	var b := _graph([["subgraph", {"graph": ResourceUID.id_to_text(uid)}]], [])
	ResourceSaver.save(b, b_path)
	var a := _graph([["subgraph", {"graph": b_path}], ["output", {}]], [])
	a = _save(a, a_path)
	var messages := a.get_diagnostics().map(func(d: Dictionary) -> String: return d.message)
	check("10: a cycle through uid:// is found where it closes", not a.compile() and messages.size() == 1 and String(messages[0]).begins_with("In cyc_b.wavegraph: Sub-graph uid://") and _mentions(a, "uses itself"), str(messages))
	ResourceUID.remove_id(uid)

	# Nesting deeper than 8 levels has its own message.
	var below := ""
	for level in 10:
		var g := _passthrough(1) if below == "" else _graph([["pin_in", {"name": "audio", "type": "audio"}], ["subgraph", {"graph": below}], ["pin_out", {"name": "audio", "type": "audio"}]],
			[[0, "value", 1, "audio"], [1, "audio", 2, "value"]])
		below = DIR + "deep_%d.wavegraph" % level
		_save(g, below)
	var deep := _graph([["subgraph", {"graph": below}], ["output", {}]], [])
	check("10: too deep says so", not deep.compile() and _mentions(deep, "nested too deep") and not _mentions(deep, "uses itself"), str(deep.get_diagnostics().slice(0, 1)))

	# A diamond: four copies per level, seven levels, would expand to 32768 nodes.
	below = ""
	for level in 7:
		var g := _passthrough(2)
		if below != "":
			g = WaveGraph.new()
			for k in 4:
				var s := g.add_node("subgraph", Vector2.ZERO)
				g.set_node_property(s, "graph", below)
		below = DIR + "wide_%d.wavegraph" % level
		_save(g, below)
	var wide := WaveGraph.new()
	for k in 4:
		var s := wide.add_node("subgraph", Vector2.ZERO)
		wide.set_node_property(s, "graph", below)
	wide.add_node("output", Vector2.ZERO)
	var t0 := Time.get_ticks_msec()
	var compiled := wide.compile()
	var ms := Time.get_ticks_msec() - t0
	check("10: a sub-graph that expands past 20000 nodes is refused, quickly", not compiled and _mentions(wide, "more than 20000 nodes") and ms < 2000, "%d ms, %s" % [ms, str(wide.get_diagnostics().slice(0, 1))])


# --- 11: dependencies --------------------------------------------------------------

func _dependencies() -> void:
	var g := _graph([["on_play", {}], ["random_clip", {"sets": [{"clips": [TONE], "weights": [1.0]}],
			"clip_settings": {TONE: {"gain_db": -3.0}, "res://removed_long_ago.wav": {"gain_db": -6.0}}}],
			["math", {"note": "res://not/a/dependency.wav"}]], [])
	check("11: only clips a node uses are dependencies", Array(g.get_clip_paths()) == [TONE], str(g.get_clip_paths()))


# --- 12: duplicate sub-graph pin names ---------------------------------------------

func _duplicate_pins() -> void:
	var sub := _graph([["pin_in", {"name": "x", "type": "audio"}], ["pin_in", {"name": "x", "type": "audio"}], ["mix", {}], ["pin_out", {"name": "audio", "type": "audio"}]],
		[[0, "value", 2, "a"], [1, "value", 2, "b"], [2, "audio", 3, "value"]])
	var path := DIR + "dup_pins.wavegraph"
	_save(sub, path)
	var parent := _graph([["on_play", {}], ["oscillator", {}], ["subgraph", {"graph": path}], ["output", {}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "x"], [2, "audio", 3, "audio"]])
	parent.compile()
	check("12: two sub-graph pins with one name get a diagnostic", _mentions(parent, "two Sub-graph Inputs named \"x\""), str(parent.get_diagnostics()))
