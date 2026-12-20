extends WGTest
## Phase 1, step 9: deterministic text .wavegraph files. Saving twice gives
## identical files; moving one node changes only its position; unknown data
## (fields, node types, top-level keys) survives a round trip.

const GRAVEL := ["res://sounds/gravel_1.wav", "res://sounds/gravel_2.wav"]
const CONCRETE := ["res://sounds/concrete_1.wav"]
const PATH := "user://step9.wavegraph"


func _ready() -> void:
	test_name = "STEP9"
	var g := WGFixtures.footstep_graph(GRAVEL, CONCRETE)
	var text := g.to_text()
	check("format is tagged and versioned", text.contains("\"format\": \"wavegraph\"") and text.contains("\"format_version\": 1"))
	check("serializing twice is identical", g.to_text() == text)

	# Save and load through Godot's resource system.
	check("saves as .wavegraph", ResourceSaver.save(g, PATH) == OK)
	var saved := FileAccess.get_file_as_string(PATH)
	check("saved file is the text form", saved == text)
	var loaded: WaveGraph = ResourceLoader.load(PATH, "", ResourceLoader.CACHE_MODE_IGNORE)
	check("loads back as a WaveGraph", loaded != null)
	if loaded:
		check("reload round-trips exactly", loaded.to_text() == text)
		check("saving the loaded graph changes nothing", ResourceSaver.save(loaded, PATH) == OK and FileAccess.get_file_as_string(PATH) == text)
		check("loaded graph compiles", loaded.compile(), str(loaded.get_diagnostics()))

	# Moving one node changes only its position lines.
	var ids := g.get_node_ids()
	g.set_node_position(ids[3], Vector2(555, 444))
	var moved := g.to_text()
	var diff := _changed_lines(text, moved)
	check("moving a node changes only its position", diff.size() == 2 and diff.all(func(l: String) -> bool: return l.contains("555") or l.contains("444")), str(diff))

	# Unknown data is kept: an extra node field, an unknown node type, a top-level key.
	var data: Dictionary = JSON.parse_string(text)
	data["future_setting"] = {"x": 1}
	data["nodes"][0]["future_field"] = "kept"
	data["nodes"].append({"id": 99, "type": "future_node", "position": [1, 2], "properties": {"knob": 3}})
	data["connections"].append({"from": 99, "from_pin": "out", "to": ids[ids.size() - 1], "to_pin": "audio"})
	var future_text := JSON.stringify(data, "\t", true)
	var future := WaveGraph.new()
	check("a file with unknown data loads", future.from_text(future_text) == OK)
	var again := future.to_text()
	check("unknown top-level key kept", again.contains("future_setting"))
	check("unknown node field kept", again.contains("\"future_field\": \"kept\""))
	check("unknown node type kept with its properties", again.contains("future_node") and again.contains("\"knob\": 3"))
	check("connections to unknown nodes kept", again.contains("\"from\": 99"))
	check("a graph with an unknown node can't play", not future.compile())
	var messages := future.get_diagnostics().map(func(d: Dictionary) -> String: return d.message)
	check("the reason names the node type", messages.any(func(m: String) -> bool: return m.contains("future_node")), str(messages))

	check("rejects a non-wavegraph file", WaveGraph.new().from_text("{\"format\": \"other\"}") != OK)
	check("rejects broken text", WaveGraph.new().from_text("{ not json") != OK)
	finish()


func _changed_lines(a: String, b: String) -> Array:
	var la := a.split("\n")
	var lb := b.split("\n")
	var out := []
	if la.size() != lb.size():
		return ["line count differs: %d vs %d" % [la.size(), lb.size()]]
	for i in la.size():
		if la[i] != lb[i]:
			out.append(lb[i].strip_edges())
	return out
