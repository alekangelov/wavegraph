class_name WGFixtures
## Builds graphs used by several tests.


## The Phase 0 footstep graph, rebuilt from nodes:
## On Play -> Random Clip (keyed by surface) -> Play Clip (pitch from Random)
##   -> Gain (0.25 + 0.75 * speed) -> Delay -> Output
static func footstep_graph(gravel: Array, concrete: Array, seed := 1234, pitch_variation := 1.0, delay_ms := 90.0, delay_mix := 0.3) -> WaveGraph:
	var g := WaveGraph.new()
	g.add_input("surface", "enum", "on_play")
	g.set_input_property("surface", "options", PackedStringArray(["Gravel", "Concrete"]))
	g.add_input("speed", "float", "continuous")
	g.set_input_property("speed", "default", 1.0)
	g.set_input_property("speed", "smoothing_ms", 20.0)

	# Execution follows dependencies, then node id. Random Clip waits for the
	# surface input; giving Random a later id makes it draw after the clip
	# pick, the same order as the Phase 0 reference (clip, then pitch).
	var on_play := g.add_node("on_play", Vector2(0, 0))
	var surface := g.add_node("input", Vector2(0, 140))
	var pick := g.add_node("random_clip", Vector2(320, 0))
	var speed := g.add_node("input", Vector2(0, 480))
	var pitch := g.add_node("random", Vector2(320, 240))
	var play := g.add_node("play_clip", Vector2(660, 40))
	var scale := g.add_node("math", Vector2(320, 440))
	var offset := g.add_node("math", Vector2(660, 440))
	var gain := g.add_node("gain", Vector2(1000, 120))
	var delay := g.add_node("delay", Vector2(1320, 120))
	var output := g.add_node("output", Vector2(1640, 140))

	g.set_node_property(pick, "sets", [{"clips": gravel}, {"clips": concrete}])
	g.set_node_property(pick, "no_repeat", 1)
	g.set_node_property(pitch, "min", -pitch_variation)
	g.set_node_property(pitch, "max", pitch_variation)
	g.set_node_property(surface, "input", "surface")
	g.set_node_property(speed, "input", "speed")
	g.set_node_property(scale, "op", "multiply")
	g.set_node_property(scale, "b", 0.75)
	g.set_node_property(offset, "op", "add")
	g.set_node_property(offset, "b", 0.25)
	g.set_node_property(delay, "time", delay_ms)
	g.set_node_property(delay, "mix", delay_mix)

	for c in [
		[on_play, "fire", pick, "pick"], [on_play, "fire", pitch, "trigger"],
		[surface, "value", pick, "key"], [pick, "clip", play, "clip"], [pick, "picked", play, "play"],
		[pitch, "value", play, "pitch"], [play, "audio", gain, "audio"],
		[speed, "value", scale, "a"], [scale, "result", offset, "a"], [offset, "result", gain, "gain"],
		[gain, "audio", delay, "audio"], [delay, "audio", output, "audio"],
	]:
		var err: String = g.connect_pins(c[0], c[1], c[2], c[3])
		assert(err == "", "fixture connection failed: %s" % err)
	g.random_seed = seed
	return g


## The same graph as the Phase 0 reference implementation.
static func footstep_reference(gravel: Array, concrete: Array, seed := 1234, pitch_variation := 1.0, delay_ms := 90.0, delay_mix := 0.3) -> WaveGraphReference:
	var r := WaveGraphReference.new()
	var a: Array[AudioStream] = []
	for p in gravel:
		a.append(load(p))
	var b: Array[AudioStream] = []
	for p in concrete:
		b.append(load(p))
	r.surface_0_clips = a
	r.surface_1_clips = b
	r.pitch_variation = pitch_variation
	r.delay_ms = delay_ms
	r.delay_mix = delay_mix
	r.no_repeat = 1
	r.random_seed = seed
	r.prepare()
	return r
