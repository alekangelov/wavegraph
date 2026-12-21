extends WGTest
## Step 54: reuse. A variant (a graph that extends another and stores only
## overrides) renders exactly like the same edits made by hand to a copy of
## its parent, and like its flattened text; saving it is byte-identical and
## stores overrides only; editing the parent reaches the variant (its own
## overrides still win); stale overrides and inheritance cycles are reported.
## Node presets: factory presets (effects and the physical models), apply,
## save to a folder and list back, diff against a preset.

const GRAVEL := ["res://sounds/gravel_1.wav", "res://sounds/gravel_2.wav", "res://sounds/gravel_3.wav"]
const CONCRETE := ["res://sounds/concrete_1.wav", "res://sounds/concrete_2.wav"]
const PARENT := "user://step54_parent.wavegraph"
const CHILD := "user://step54_child.wavegraph"
const PRESETS := "user://step54_presets"
const PLAYS := [[0, 1.0], [1, 0.3], [0, 0.6], [1, 0.9]]


func _ready() -> void:
	test_name = "STEP54"
	await _variants()
	_presets()
	finish()


func _variants() -> void:
	var made := WGFixtures.footstep_graph(GRAVEL, CONCRETE, 31)
	check("the parent saves", ResourceSaver.save(made, PARENT) == OK)
	var parent: WaveGraph = ResourceLoader.load(PARENT, "", ResourceLoader.CACHE_MODE_REPLACE)
	var delay := _node_of(parent, "delay")
	var pick := _node_of(parent, "random_clip")
	var pitch := _node_of(parent, "random")
	var gain := _node_of(parent, "gain")
	var output := _node_of(parent, "output")

	# A new variant: no overrides yet, renders like its parent.
	var text := parent.make_variant_text()
	check("a variant names its parent", text.contains("\"extends\": \"%s\"" % PARENT), text)
	var fresh := WaveGraph.new()
	fresh.from_text(text)
	check("a variant saves", ResourceSaver.save(fresh, CHILD) == OK)
	var child: WaveGraph = ResourceLoader.load(CHILD, "", ResourceLoader.CACHE_MODE_REPLACE)
	check("it is a variant of the parent", child.is_variant() and child.get_parent_path() == PARENT)
	check("it compiles", child.compile(), str(child.get_diagnostics()))
	check("it plays", WGTest.peak(_render(child)) > 0.05)
	check("with no overrides it renders like its parent", _render(child) == _render(parent))
	check("it lists the parent's inputs", child.get_inputs().size() == 2)

	# Overrides: node settings, a clip set and an input default, through the
	# normal editing calls; plus an added node on a rewired path.
	var hand := WaveGraph.new()
	hand.from_text(parent.to_text())
	for g in [child, hand]:
		g.set_node_property(delay, "time", 160.0)
		g.set_node_property(delay, "mix", 0.45)
		g.set_node_property(pitch, "max", 3.0)
		g.set_node_property(pick, "sets", [{"clips": CONCRETE}, {"clips": GRAVEL}])
		g.set_input_property("speed", "default", 0.4)
		g.disconnect_pins(delay, "audio", output, "audio")
		var extra: int = g.add_node("filter", Vector2(1500, 300))
		g.set_node_property(extra, "cutoff", 1800.0)
		g.connect_pins(delay, "audio", extra, "audio")
		g.connect_pins(extra, "audio", output, "audio")
	await _settle()
	check("the variant compiles with its overrides", child.compile(), str(child.get_diagnostics()))
	var expected := _render(hand)
	check("an inherited graph renders exactly like the same edits made by hand", _render(child) == expected)
	var flat := WaveGraph.new()
	flat.from_text(child.get_flattened_text())
	check("and like its flattened equivalent", not flat.is_variant() and _render(flat) == expected)
	check("an added node is marked added, a parent node inherited",
			child.get_node_origin(_last_node(child)) == "added" and child.get_node_origin(gain) == "inherited")
	check("overridden values are known", child.is_overridden(delay, "time") and not child.is_overridden(gain))

	# Saved, the variant holds overrides only and reloads byte-identical.
	check("the variant saves", ResourceSaver.save(child, CHILD) == OK)
	var saved := FileAccess.get_file_as_string(CHILD)
	check("the file stores overrides, not the parent's nodes",
			saved.contains("\"overrides\"") and saved.contains("\"removed_connections\"") and not saved.contains("\"on_play\""), saved.left(400))
	var reloaded: WaveGraph = ResourceLoader.load(CHILD, "", ResourceLoader.CACHE_MODE_REPLACE)
	check("load -> save is byte-identical", reloaded.to_text() == saved)
	check("the reloaded variant renders the same", _render(reloaded) == expected)
	child = reloaded

	# Editing the parent reaches the variant; the variant's own override wins.
	parent.set_node_property(delay, "time", 40.0) # overridden in the variant: no effect there
	parent.set_node_property(_node_of(parent, "math"), "b", 0.5) # inherited: follows
	hand.set_node_property(_node_of(hand, "math"), "b", 0.5)
	await _settle()
	var after := _render(child)
	check("a parent edit propagates to the variant", after != expected and after == _render(hand))
	check("and the variant still saves only its overrides", not child.to_text().contains("\"b\": 0.5"))

	# Revert to parent.
	check("an override can be reverted", child.revert_override(delay, "mix") and not child.is_overridden(delay, "mix"))
	check("the reverted value is the parent's", is_equal_approx(float(child.get_node_property(delay, "mix")), float(parent.get_node_property(delay, "mix"))))

	# Stale overrides warn; cycles and missing parents are errors.
	var stale := WaveGraph.new()
	stale.from_text(text.replace("\"overrides\": {}", "\"overrides\": {\"nodes\": {\"9999\": {\"properties\": {\"gain\": 0.5}}}}"))
	check("a stale override still compiles", stale.compile(), str(stale.get_diagnostics()))
	check("and says its parent node is gone", _mentions(stale, "no longer has a node with that id"), str(stale.get_diagnostics()))
	_write("user://step54_loop_a.wavegraph", text.replace(PARENT, "user://step54_loop_b.wavegraph"))
	_write("user://step54_loop_b.wavegraph", text.replace(PARENT, "user://step54_loop_a.wavegraph"))
	var loop: WaveGraph = ResourceLoader.load("user://step54_loop_a.wavegraph", "", ResourceLoader.CACHE_MODE_REPLACE)
	check("an inheritance cycle is refused", not loop.compile() and _mentions(loop, "Inheritance cycle"), str(loop.get_diagnostics()))
	var orphan := WaveGraph.new()
	orphan.from_text(text.replace(PARENT, "user://step54_no_such.wavegraph"))
	check("a missing parent is refused", not orphan.compile() and _mentions(orphan, "Missing parent graph"), str(orphan.get_diagnostics()))


func _presets() -> void:
	check("factory presets for the effects", WaveGraph.get_factory_presets("reverb").size() >= 3 and WaveGraph.get_factory_presets("delay").size() >= 3)
	check("and for the physical models", WaveGraph.get_factory_presets("pro_string").size() == 6 and WaveGraph.get_factory_presets("pro_modal_impact").size() == 5)
	var g := WGFixtures.footstep_graph(GRAVEL, CONCRETE, 31)
	var delay := _node_of(g, "delay")
	var echo: Dictionary = {}
	for p in WaveGraph.get_factory_presets("delay"):
		if p.name == "Echo":
			echo = p
	check("a factory preset is found by name", not echo.is_empty())
	var diff := g.preset_diff(delay, echo)
	check("the diff lists what differs from the preset", diff.has("time") and diff.has("feedback"), str(diff))
	check("a preset applies", g.apply_preset(delay, echo) and is_equal_approx(float(g.get_node_property(delay, "time")), 340.0))
	check("then nothing differs", g.preset_diff(delay, echo).is_empty())
	g.set_node_property(delay, "time", 222.0)
	check("a node's settings save as a project preset", g.save_preset(delay, "My Echo", PRESETS) == OK)
	var mine: Dictionary = {}
	for p in WaveGraph.list_presets("delay", PRESETS):
		if p.name == "My Echo":
			mine = p
	check("and list back with the factory ones", not mine.is_empty() and String(mine.path).ends_with("delay/my_echo.wgpreset"), str(mine))
	var other := WGFixtures.footstep_graph(GRAVEL, CONCRETE, 31)
	check("a saved preset applies to another graph", other.apply_preset(delay, mine) and is_equal_approx(float(other.get_node_property(delay, "time")), 222.0))
	check("a preset for another node type is refused", not other.apply_preset(_node_of(other, "gain"), mine))
	var file := FileAccess.get_file_as_string(String(mine.path))
	check("the preset file is deterministic JSON", file == String(g.make_preset(delay, "My Echo").text), file)


func _render(g: WaveGraph) -> PackedVector2Array:
	g.reset_random()
	var out := PackedVector2Array()
	for p in PLAYS:
		out.append_array(g.render_voice({"surface": p[0], "speed": p[1]}, 60000, [{"frame": 3000, "input": "speed", "value": 0.5}]))
	return out


func _node_of(g: WaveGraph, type: String) -> int:
	for id in g.get_node_ids():
		if g.get_node(id).type == type:
			return id
	return -1


func _last_node(g: WaveGraph) -> int:
	var ids := g.get_node_ids()
	ids.sort()
	return ids[ids.size() - 1]


func _mentions(g: WaveGraph, text: String) -> bool:
	return g.get_diagnostics().any(func(d: Dictionary) -> bool: return String(d.message).contains(text))


func _write(path: String, text: String) -> void:
	var f := FileAccess.open(path, FileAccess.WRITE)
	f.store_string(text)


func _settle() -> void:
	await get_tree().process_frame
	await get_tree().process_frame
