extends WGTest
## Phase 1, step 11: the Phase 0 footstep graph rebuilt from nodes renders the
## same as the hard-coded reference, with the same seed and inputs. Picks and
## pitch offsets match exactly; voice lengths match to the frame; samples
## match within the small difference from per-block (vs per-sample) gain
## ramps.

const GRAVEL := ["res://sounds/gravel_1.wav", "res://sounds/gravel_2.wav", "res://sounds/gravel_3.wav"]
const CONCRETE := ["res://sounds/concrete_1.wav", "res://sounds/concrete_2.wav", "res://sounds/concrete_3.wav"]


func _ready() -> void:
	test_name = "STEP11"
	var graph := WGFixtures.footstep_graph(GRAVEL, CONCRETE, 4242)
	var ref := WGFixtures.footstep_reference(GRAVEL, CONCRETE, 4242)
	check("graph compiles", graph.compile(), str(graph.get_diagnostics()))
	graph.reset_random()
	ref.reset_random()

	var worst := 0.0
	var lengths_match := true
	var all_audible := true
	var plays := [
		[0, 1.0, []], [1, 0.2, []], [0, 0.5, []], [0, 0.9, []], [1, 1.0, []], [1, 0.4, []],
		# A speed change while the step rings: the ramp starts at the same block.
		[0, 0.2, [{"frame": 4096, "input": "speed", "value": 0.8}]],
		[1, 0.9, [{"frame": 2048, "input": "speed", "value": 0.1}]],
	]
	for p in plays:
		var inputs := {"surface": p[0], "speed": p[1]}
		var a := graph.render_voice(inputs, 200000, p[2])
		var b := ref.render_voice(inputs, 200000, p[2])
		lengths_match = lengths_match and a.size() == b.size()
		all_audible = all_audible and WGTest.peak(a) > 0.1
		for i in mini(a.size(), b.size()):
			worst = maxf(worst, maxf(absf(a[i].x - b[i].x), absf(a[i].y - b[i].y)))
	check("every voice has the reference's length", lengths_match)
	check("every voice is audible", all_audible)
	check("samples match the reference", worst < 0.01, "largest difference %.6f" % worst)

	# Same seed, same picks: two runs of the graph are bit-identical.
	graph.reset_random()
	var first := graph.render_voice({"surface": 1, "speed": 0.7}, 200000)
	graph.reset_random()
	check("same seed renders identically", graph.render_voice({"surface": 1, "speed": 0.7}, 200000) == first)

	# Block size doesn't change the result.
	var renders := []
	for size in [64, 128, 256]:
		var g := WGFixtures.footstep_graph(GRAVEL, CONCRETE, 99)
		g.block_size = size
		g.compile()
		g.reset_random()
		var r := PackedVector2Array()
		for s in 4:
			r.append_array(g.render_voice({"surface": s % 2, "speed": 0.6}, 200000, [{"frame": 1000, "input": "speed", "value": 0.3}]))
		renders.append(r)
	var block_diff := 0.0
	for i in renders[0].size():
		for k in [1, 2]:
			if i < renders[k].size():
				block_diff = maxf(block_diff, (renders[0][i] - renders[k][i]).abs().length())
	check("block sizes 64, 128 and 256 agree", renders[0].size() == renders[1].size() and renders[1].size() == renders[2].size() and block_diff < 0.01, "%d frames, largest difference %.6f" % [renders[0].size(), block_diff])
	finish()
