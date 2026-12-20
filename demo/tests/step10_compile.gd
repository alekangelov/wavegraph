extends WGTest
## Phase 1, step 10: compile. Cycles, type and unit mismatches, doubled
## sources and missing assets are refused with a message naming the node;
## an invalid draft still saves, but can't play.

func _ready() -> void:
	test_name = "STEP10"
	var good := WGFixtures.footstep_graph(["res://sounds/gravel_1.wav"], ["res://sounds/concrete_1.wav"])
	check("the footstep graph compiles", good.compile(), str(good.get_diagnostics()))
	check("and is playable", good.is_playable())

	# Refused while editing.
	var g := WaveGraph.new()
	var a := g.add_node("gain", Vector2.ZERO)
	var b := g.add_node("gain", Vector2.ZERO)
	var m := g.add_node("math", Vector2.ZERO)
	var env := g.add_node("envelope_ad", Vector2.ZERO)
	var clip := g.add_node("play_clip", Vector2.ZERO)
	check("connects audio to audio", g.connect_pins(a, "audio", b, "audio") == "")
	check("refuses a loop", g.connect_pins(b, "audio", a, "audio").contains("loop"))
	check("refuses a type mismatch", g.connect_pins(a, "audio", m, "a").contains("Can't connect audio to float"))
	check("refuses a unit mismatch", g.connect_pins(env, "value", clip, "pitch").contains("Unit mismatch"))
	check("allows unitless into a unit", g.connect_pins(m, "result", clip, "pitch") == "")
	check("refuses a second source", g.connect_pins(m, "result", b, "gain") == "" and g.connect_pins(m, "result", a, "gain") == "" and g.connect_pins(env, "value", a, "gain") != "")
	check("refuses connecting a node to itself", g.connect_pins(a, "audio", a, "audio") != "")

	# Refused at compile time (a hand-edited or merged file).
	var looped := WaveGraph.new()
	var text := good.to_text()
	var data: Dictionary = JSON.parse_string(text)
	var gain_id := -1
	var delay_id := -1
	for n: Dictionary in data.nodes:
		if n.type == "gain":
			gain_id = n.id
		if n.type == "delay":
			delay_id = n.id
	# Feed the delay back into the gain in place of the clip: gain -> delay -> gain.
	data.connections = data.connections.filter(func(c: Dictionary) -> bool: return not (c.to == gain_id and c.to_pin == "audio"))
	data.connections.append({"from": delay_id, "from_pin": "audio", "to": gain_id, "to_pin": "audio"})
	looped.from_text(JSON.stringify(data, "\t", true))
	check("a loop in a file is refused", not looped.compile())
	check("the loop diagnostic names its nodes", _has(looped, "loop", gain_id), str(looped.get_diagnostics()))

	var missing := WGFixtures.footstep_graph(["res://sounds/gravel_1.wav", "res://sounds/no_such_file.wav"], ["res://sounds/concrete_1.wav"])
	check("a missing clip is refused", not missing.compile())
	check("the diagnostic names the missing file", _has(missing, "no_such_file.wav", -2), str(missing.get_diagnostics()))

	var empty := WaveGraph.new()
	var n := empty.add_node("random_clip", Vector2.ZERO)
	empty.set_node_property(n, "sets", [{"clips": ["res://sounds/gravel_1.wav"], "weights": [0.0]}])
	var p := empty.add_node("play_clip", Vector2.ZERO)
	var o := empty.add_node("output", Vector2.ZERO)
	empty.connect_pins(n, "clip", p, "clip")
	empty.connect_pins(p, "audio", o, "audio")
	check("an all-zero clip set is refused", not empty.compile() and _has(empty, "every weight is zero", n))

	# A node that can't reach the Output is left out, with a warning.
	var dangling_node := WaveGraph.new()
	dangling_node.add_node("output", Vector2.ZERO)
	var lonely := dangling_node.add_node("delay", Vector2.ZERO)
	check("a node not wired to the Output is reported as having no effect", dangling_node.compile() and _has(dangling_node, "no effect", lonely))

	var no_output := WaveGraph.new()
	no_output.add_node("on_play", Vector2.ZERO)
	check("a graph without Output is refused", not no_output.compile() and _has(no_output, "Output", -1))

	var dangling := WaveGraph.new()
	dangling.add_node("output", Vector2.ZERO)
	var reader := dangling.add_node("input", Vector2.ZERO)
	dangling.set_node_property(reader, "input", "nope")
	check("a Graph Input reading a missing input is refused", not dangling.compile() and _has(dangling, "isn't one of the graph's inputs", reader))

	# An invalid draft saves and reloads with its problem intact, but stays silent.
	check("an invalid draft still saves", ResourceSaver.save(missing, "user://draft.wavegraph") == OK)
	var reloaded: WaveGraph = ResourceLoader.load("user://draft.wavegraph", "", ResourceLoader.CACHE_MODE_IGNORE)
	check("and reloads unchanged", reloaded != null and reloaded.to_text() == missing.to_text())
	var player := AudioStreamPlayer.new()
	player.stream = reloaded
	add_child(player)
	player.play()
	await wait_seconds(0.3)
	var trace: Array = reloaded.get_voice_trace()
	check("an invalid draft plays nothing", trace.size() == 1 and trace[0].frames_mixed == 0, str(trace))

	# Warnings don't block playback.
	var quiet := WaveGraph.new()
	quiet.add_node("output", Vector2.ZERO)
	check("warnings allow compiling", quiet.compile() and quiet.get_diagnostics().size() >= 1)
	finish()


## True when a diagnostic's message contains p_text and names p_node
## (-1: graph-level, -2: any node).
func _has(g: WaveGraph, text: String, node: int) -> bool:
	for d: Dictionary in g.get_diagnostics():
		if d.message.contains(text) and (node == -2 or d.node == node):
			return true
	return false
