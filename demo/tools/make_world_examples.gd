extends SceneTree
## Writes the graphs of examples/world: godot --headless --path demo -s res://tools/make_world_examples.gd

const DIR := "res://examples/world/"


func _init() -> void:
	_save(_occlusion(), "world_occlusion.wavegraph")
	_save(_whoosh(), "passby_whoosh.wavegraph")
	_save(_passby(), "world_passby.wavegraph")
	_save(_impact(), "impact.wavegraph")
	quit()


func _save(g: WaveGraph, file: String) -> void:
	var ok := g.compile()
	var err := ResourceSaver.save(g, DIR + file)
	print("%s: compiles %s, saved %s %s" % [file, ok, error_string(err), "" if ok else str(g.get_diagnostics())])


## nodes: {name: [type, position, props]}; wires: [from, pin, to, pin].
func _build(g: WaveGraph, nodes: Dictionary, wires: Array) -> Dictionary:
	var ids := {}
	for name: String in nodes:
		var n: Array = nodes[name]
		ids[name] = g.add_node(n[0], n[1])
		for k in n[2]:
			g.set_node_property(ids[name], k, n[2][k])
	for w in wires:
		var e := g.connect_pins(ids[w[0]], w[1], ids[w[2]], w[3])
		assert(e == "", "%s: %s" % [w, e])
	return ids


## A machine hum that sounds muffled and quieter behind walls, and takes the
## reverb of the room it's in (0 outside: dry, 1 small room, 2 hall).
func _occlusion() -> WaveGraph:
	var g := WaveGraph.new()
	_build(g, {
		"play": ["on_play", Vector2(0, 0), {}],
		"hum": ["oscillator", Vector2(240, -80), {"wave": "saw", "frequency": 110.0, "level": 0.25}],
		"hiss": ["noise", Vector2(240, 120), {"color": "pink", "level": 0.08}],
		"mix": ["mix", Vector2(500, 0), {}],
		"world": ["spatial_info", Vector2(240, 320), {}],
		"cutoff": ["curve", Vector2(500, 260), {"points": [0.0, 12000.0, 1.0, 600.0]}],
		"level": ["curve", Vector2(500, 420), {"points": [0.0, 1.0, 1.0, 0.3]}],
		"muffle": ["filter", Vector2(760, 0), {"mode": "lowpass"}],
		"gain": ["gain", Vector2(1000, 0), {}],
		"small": ["reverb", Vector2(1240, 120), {"room": 0.35, "damping": 0.6, "mix": 0.35}],
		"hall": ["reverb", Vector2(1240, 300), {"room": 0.9, "damping": 0.3, "mix": 0.5}],
		"rooms": ["state_blend", Vector2(1500, 0), {"time": 400.0}],
		"out": ["output", Vector2(1760, 0), {}],
	}, [
		["play", "fire", "hum", "play"], ["play", "fire", "hiss", "start"],
		["hum", "audio", "mix", "a"], ["hiss", "audio", "mix", "b"],
		["world", "occlusion", "cutoff", "x"], ["world", "occlusion", "level", "x"],
		["cutoff", "y", "muffle", "cutoff"], ["level", "y", "gain", "gain"],
		["mix", "audio", "muffle", "audio"], ["muffle", "audio", "gain", "audio"],
		["gain", "audio", "rooms", "a"], ["gain", "audio", "small", "audio"], ["gain", "audio", "hall", "audio"],
		["small", "audio", "rooms", "b"], ["hall", "audio", "rooms", "c"],
		["world", "room", "rooms", "state"], ["rooms", "audio", "out", "audio"],
	])
	return g


## Sub-graph: Doppler on the sound plus an air whoosh that swells as the
## source rushes past (bright when fast, loud when close).
func _whoosh() -> WaveGraph:
	var g := WaveGraph.new()
	_build(g, {
		"in": ["pin_in", Vector2(0, 0), {"name": "audio", "type": "audio"}],
		"start": ["pin_in", Vector2(0, 200), {"name": "start", "type": "trigger"}],
		"world": ["spatial_info", Vector2(0, 400), {}],
		"doppler": ["doppler", Vector2(300, 0), {"amount": 1.0}],
		"near": ["curve", Vector2(300, 400), {"points": [0.0, 1.0, 5.0, 0.6, 40.0, 0.05]}],
		"body": ["gain", Vector2(560, 0), {}],
		"air": ["noise", Vector2(300, 200), {"color": "pink", "level": 0.4}],
		"bright": ["curve", Vector2(560, 420), {"points": [-40.0, 3500.0, 0.0, 500.0, 40.0, 3500.0]}],
		"band": ["filter", Vector2(560, 200), {"mode": "bandpass", "resonance": 1.2}],
		"swell": ["curve", Vector2(800, 420), {"points": [0.0, 0.8, 3.0, 0.5, 12.0, 0.0]}],
		"air_gain": ["gain", Vector2(800, 200), {}],
		"mix": ["mix", Vector2(1040, 60), {}],
		"out": ["pin_out", Vector2(1280, 60), {"name": "audio", "type": "audio"}],
	}, [
		["in", "value", "doppler", "audio"], ["world", "approach", "doppler", "speed"],
		["world", "distance", "near", "x"], ["doppler", "audio", "body", "audio"], ["near", "y", "body", "gain"],
		["start", "value", "air", "start"], ["air", "audio", "band", "audio"],
		["world", "approach", "bright", "x"], ["bright", "y", "band", "cutoff"],
		["world", "distance", "swell", "x"], ["band", "audio", "air_gain", "audio"], ["swell", "y", "air_gain", "gain"],
		["body", "audio", "mix", "a"], ["air_gain", "audio", "mix", "b"], ["mix", "audio", "out", "value"],
	])
	return g


## A car-like drone going past, through the whoosh sub-graph.
func _passby() -> WaveGraph:
	var g := WaveGraph.new()
	_build(g, {
		"play": ["on_play", Vector2(0, 0), {}],
		"engine": ["oscillator", Vector2(240, 0), {"wave": "saw", "frequency": 95.0, "level": 0.3}],
		"tone": ["filter", Vector2(480, 0), {"mode": "lowpass", "cutoff": 1800.0}],
		"whoosh": ["subgraph", Vector2(720, 0), {"graph": DIR + "passby_whoosh.wavegraph"}],
		"out": ["output", Vector2(980, 0), {}],
	}, [
		["play", "fire", "engine", "play"], ["play", "fire", "whoosh", "start"],
		["engine", "audio", "tone", "audio"], ["tone", "audio", "whoosh", "audio"], ["whoosh", "audio", "out", "audio"],
	])
	return g


## Rigid-body impacts (WaveGraphImpactEmitter sets the three inputs and
## plays): the material picks a clip set, energy sets loudness and a little
## pitch, gentle touches stay silent, and loud hits are captioned.
func _impact() -> WaveGraph:
	var g := WaveGraph.new()
	g.add_input("impact_speed", "float", "on_play")
	g.set_input_property("impact_speed", "max", 100.0)
	g.add_input("impact_mass", "float", "on_play")
	g.set_input_property("impact_mass", "max", 1000.0)
	g.set_input_property("impact_mass", "default", 1.0)
	g.add_input("impact_material", "enum", "on_play")
	g.set_input_property("impact_material", "options", PackedStringArray(["Wood", "Metal", "Stone", "Glass", "Flesh", "Dirt"]))
	var c := "res://sounds/concrete_%d.wav"
	var gr := "res://sounds/gravel_%d.wav"
	var ids := _build(g, {
		"play": ["on_play", Vector2(0, 0), {}],
		"speed": ["input", Vector2(0, 160), {"input": "impact_speed"}],
		"mass": ["input", Vector2(0, 280), {"input": "impact_mass"}],
		"material": ["input", Vector2(0, 400), {"input": "impact_material"}],
		"impact": ["impact", Vector2(280, 100), {"threshold": 0.2, "cooldown": 60.0}],
		"pick": ["random_clip", Vector2(560, 0), {"sets": [
			{"clips": [c % 1, c % 2]}, # wood
			{"clips": ["res://examples/weapon/sounds/shot_transient_1.wav", "res://examples/weapon/sounds/shot_transient_2.wav"]}, # metal
			{"clips": [c % 1, c % 2, c % 3]}, # stone
			{"clips": ["res://examples/ui/sounds/ui_blip.wav"]}, # glass
			{"clips": ["res://examples/weapon/sounds/shot_body.wav"]}, # flesh
			{"clips": [gr % 1, gr % 2, gr % 3]}, # dirt
		], "no_repeat": 1}],
		"pitch": ["random", Vector2(560, 200), {"min": -1.5, "max": 1.5}],
		"voice": ["play_clip", Vector2(820, 0), {}],
		"gain": ["gain", Vector2(1060, 0), {}],
		"caption": ["caption", Vector2(820, 300), {"text": "Loud crash {direction}", "priority": 1.0, "duration": 1500.0}],
		"loud": ["compare", Vector2(560, 360), {"op": "greater", "b": 0.8}],
		"which": ["switch", Vector2(820, 420), {}],
		"out": ["output", Vector2(1300, 0), {}],
	}, [
		["play", "fire", "impact", "hit"], ["speed", "value", "impact", "speed"], ["mass", "value", "impact", "mass"], ["material", "value", "impact", "material"],
		["impact", "passed", "pick", "pick"], ["impact", "passed", "pitch", "trigger"], ["impact", "clip_set", "pick", "key"],
		["pick", "clip", "voice", "clip"], ["pick", "picked", "voice", "play"], ["pitch", "value", "voice", "pitch"],
		["voice", "audio", "gain", "audio"], ["impact", "gain", "gain", "gain"], ["gain", "audio", "out", "audio"],
		["impact", "gain", "loud", "a"], ["impact", "passed", "which", "trigger"], ["loud", "result", "which", "condition"], ["which", "true", "caption", "show"],
	])
	return g
