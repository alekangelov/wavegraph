extends WGTest
## Phase 1, step 15: sub-graphs. Turning a selection into a reusable resource
## generates boundary pins and keeps external wires; seeded renders match
## before and after; pins are renamable; recursion and missing files are
## refused; a sub-graph file previews on its own and can be used twice.

const GRAVEL := ["res://sounds/gravel_1.wav", "res://sounds/gravel_2.wav", "res://sounds/gravel_3.wav"]
const CONCRETE := ["res://sounds/concrete_1.wav", "res://sounds/concrete_2.wav"]
const SUB := "user://step15_steps.wavegraph"
const PLAYS := [[0, 1.0], [1, 0.3], [0, 0.6], [1, 0.9], [0, 0.2]]


func _ready() -> void:
	test_name = "STEP15"
	var g := WGFixtures.footstep_graph(GRAVEL, CONCRETE, 31)
	await _settle()
	var reference := _render(g)

	# Wrap everything between the inputs and the Delay in a sub-graph.
	var wrap := []
	for id in g.get_node_ids():
		if g.get_node(id).type in ["random_clip", "random", "play_clip", "math", "gain"]:
			wrap.append(id)
	var sub_id := g.make_subgraph(PackedInt32Array(wrap), SUB)
	await _settle()
	check("the selection becomes one Sub-graph node", sub_id > 0 and g.get_node(sub_id).type == "subgraph" and g.get_node_ids().size() == 11 - wrap.size() + 1)
	var pins := g.get_node_pins(sub_id)
	var in_names := (pins.inputs as Array).map(func(p: Dictionary) -> String: return p.id)
	var out_names := (pins.outputs as Array).map(func(p: Dictionary) -> String: return p.id)
	check("boundary pins are generated with useful names", in_names.has("surface") and in_names.has("speed") and in_names.has("fire") and out_names == ["audio"], "in %s, out %s" % [in_names, out_names])
	# On Play (one pin, though it fed two nodes inside), surface, speed, and audio out to the Delay.
	check("external wires are kept", g.get_connections().filter(func(c: Dictionary) -> bool: return c.to == sub_id or c.from == sub_id).size() == 4, str(g.get_connections()))
	check("the graph still compiles", g.compile(), str(g.get_diagnostics()))
	check("seeded renders match before and after", _render(g) == reference)

	# The sub-graph file stands on its own.
	var sub: WaveGraph = ResourceLoader.load(SUB, "", ResourceLoader.CACHE_MODE_IGNORE)
	check("the sub-graph is saved as a .wavegraph", sub != null and sub.get_node_ids().size() == wrap.size() + 4)
	check("a sub-graph file previews on its own", sub.compile(), str(sub.get_diagnostics()))
	check("and makes sound", WGTest.peak(sub.render_voice({}, 30000)) > 0.05)

	# Rename a pin: the file and this graph's wires follow; the sound doesn't change.
	g.rename_subgraph_pin(sub_id, "speed", "pace")
	await _settle()
	var renamed := (g.get_node_pins(sub_id).inputs as Array).map(func(p: Dictionary) -> String: return p.id)
	check("a pin can be renamed", renamed.has("pace") and not renamed.has("speed"), str(renamed))
	check("wires follow the rename", g.get_connections().any(func(c: Dictionary) -> bool: return c.to == sub_id and c.to_pin == "pace"))
	check("the renamed graph renders the same", g.compile() and _render(g) == reference)
	g.rename_subgraph_pin(sub_id, "pace", "speed")
	await _settle()
	check("it renames back", (g.get_node_pins(sub_id).inputs as Array).any(func(p: Dictionary) -> bool: return p.id == "speed"))

	# Save and reopen the parent.
	ResourceSaver.save(g, "user://step15_parent.wavegraph")
	var reopened: WaveGraph = ResourceLoader.load("user://step15_parent.wavegraph", "", ResourceLoader.CACHE_MODE_IGNORE)
	check("a graph with a sub-graph reopens and renders the same", reopened.compile() and _render(reopened) == reference)

	# The same sub-graph used twice: inner ids are remapped, both play.
	var twice := WaveGraph.new()
	twice.add_input("surface", "enum", "on_play")
	twice.set_input_property("surface", "options", PackedStringArray(["Gravel", "Concrete"]))
	twice.add_input("speed", "float", "continuous")
	var on_play := twice.add_node("on_play", Vector2.ZERO)
	var s_in := twice.add_node("input", Vector2.ZERO)
	twice.set_node_property(s_in, "input", "surface")
	var a := twice.add_node("subgraph", Vector2.ZERO)
	var b := twice.add_node("subgraph", Vector2.ZERO)
	twice.set_node_property(a, "graph", SUB)
	twice.set_node_property(b, "graph", SUB)
	var mix := twice.add_node("mix", Vector2.ZERO)
	var out := twice.add_node("output", Vector2.ZERO)
	for c in [[on_play, "fire", a, "fire"], [on_play, "fire", b, "fire"], [s_in, "value", a, "surface"], [s_in, "value", b, "surface"],
			[a, "audio", mix, "a"], [b, "audio", mix, "b"], [mix, "audio", out, "audio"]]:
		var err := twice.connect_pins(c[0], c[1], c[2], c[3])
		check("wire into a sub-graph pin: %s" % c[3], err == "", err)
	check("a sub-graph used twice compiles", twice.compile(), str(twice.get_diagnostics()))
	check("and plays", WGTest.peak(twice.render_voice({"surface": 1, "speed": 1.0}, 30000)) > 0.05)

	# Recursion is refused, directly or through another file.
	var loop_a := WaveGraph.new()
	loop_a.add_node("output", Vector2.ZERO)
	var la := loop_a.add_node("subgraph", Vector2.ZERO)
	loop_a.set_node_property(la, "graph", "user://step15_loop_b.wavegraph")
	ResourceSaver.save(loop_a, "user://step15_loop_a.wavegraph")
	var loop_b := WaveGraph.new()
	var lb := loop_b.add_node("subgraph", Vector2.ZERO)
	loop_b.set_node_property(lb, "graph", "user://step15_loop_a.wavegraph")
	ResourceSaver.save(loop_b, "user://step15_loop_b.wavegraph")
	var cyclic: WaveGraph = ResourceLoader.load("user://step15_loop_a.wavegraph", "", ResourceLoader.CACHE_MODE_REPLACE)
	check("a sub-graph cycle is refused", not cyclic.compile() and _mentions(cyclic, "uses itself"), str(cyclic.get_diagnostics()))

	var missing := WaveGraph.new()
	missing.add_node("output", Vector2.ZERO)
	var m := missing.add_node("subgraph", Vector2.ZERO)
	missing.set_node_property(m, "graph", "res://no_such.wavegraph")
	check("a missing sub-graph file is refused", not missing.compile() and _mentions(missing, "Missing sub-graph"))
	finish()


func _render(g: WaveGraph) -> PackedVector2Array:
	g.reset_random()
	var out := PackedVector2Array()
	for p in PLAYS:
		out.append_array(g.render_voice({"surface": p[0], "speed": p[1]}, 100000, [{"frame": 3000, "input": "speed", "value": 0.5}]))
	return out


func _mentions(g: WaveGraph, text: String) -> bool:
	return g.get_diagnostics().any(func(d: Dictionary) -> bool: return String(d.message).contains(text))


func _settle() -> void:
	await get_tree().process_frame
	await get_tree().process_frame
