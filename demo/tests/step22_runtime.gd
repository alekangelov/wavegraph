extends WGTest
## v1 runtime additions: trigger inputs fired from game code (one voice with
## playback.fire(), every voice with graph.fire()), the Output's Hold setting
## (a voice that waits for triggers) and its Finish trigger (fade out, end).

const CLICK := "res://tests/fixtures/click_2ms.wav"
const LOOP := "res://tests/fixtures/tone_loop_317hz.wav"
var rate := 44100.0


func _ready() -> void:
	test_name = "STEP22"
	rate = AudioServer.get_mix_rate()
	_trigger_inputs()
	_finish()
	await _graph_wide_fire()
	_live_inspection()
	_laser_example()
	finish()


func _click_graph(hold: bool) -> WaveGraph:
	var g := WaveGraph.new()
	g.add_input("hit", "trigger")
	g.add_node("on_play", Vector2.ZERO)
	var input := g.add_node("input", Vector2.ZERO)
	g.set_node_property(input, "input", "hit")
	var seq := g.add_node("clip_sequence", Vector2.ZERO)
	g.set_node_property(seq, "clips", [CLICK])
	g.set_node_property(seq, "loop", true)
	var play := g.add_node("play_clip", Vector2.ZERO)
	var out := g.add_node("output", Vector2.ZERO)
	g.set_node_property(out, "hold", hold)
	g.connect_pins(input, "value", seq, "next")
	g.connect_pins(seq, "picked", play, "play")
	g.connect_pins(seq, "clip", play, "clip")
	g.connect_pins(play, "audio", out, "audio")
	return g


func _onsets(frames: PackedVector2Array) -> Array:
	var out := []
	var quiet := 0
	for i in frames.size():
		var a := absf(frames[i].x)
		if a > 0.05 and quiet > int(rate * 0.02):
			out.append(i)
			quiet = 0
		elif a <= 0.05:
			quiet += 1
	return out


func _trigger_inputs() -> void:
	var g := _click_graph(true)
	check("a graph with a trigger input compiles", g.compile(), str(g.get_diagnostics()))
	var probe := AudioStreamPlayer.new()
	probe.stream = g
	var params := probe.get_property_list().map(func(d: Dictionary) -> String: return d.name).filter(func(n: String) -> bool: return n.begins_with("parameters/"))
	check("trigger inputs aren't player parameters", not params.has("parameters/hit"), str(params))
	probe.free()
	var at := [int(rate * 0.2), int(rate * 0.5), int(rate * 0.7)]
	var changes := at.map(func(f: int) -> Dictionary: return {"frame": f, "input": "hit", "value": true})
	var frames := g.render_voice({}, int(rate), changes)
	check("with Hold on, the voice waits for triggers", frames.size() == int(rate), "%d frames" % frames.size())
	var onsets := _onsets(frames)
	check("each fire plays once", onsets.size() == 3, str(onsets))
	var late := []
	for i in mini(onsets.size(), at.size()):
		late.append(onsets[i] - at[i])
	check("fires land at the next block (within 256 frames)", late.size() == 3 and late.all(func(d: int) -> bool: return d >= 0 and d <= 256), str(late))

	var g2 := _click_graph(false)
	var short := g2.render_voice({}, int(rate), changes)
	check("without Hold, a voice with nothing to play ends at once", short.size() <= 256, "%d frames" % short.size())


func _finish() -> void:
	var g := WaveGraph.new()
	g.add_input("stop", "trigger")
	var on_play := g.add_node("on_play", Vector2.ZERO)
	var input := g.add_node("input", Vector2.ZERO)
	g.set_node_property(input, "input", "stop")
	var seq := g.add_node("clip_sequence", Vector2.ZERO)
	g.set_node_property(seq, "clips", [LOOP])
	var loop := g.add_node("loop_clip", Vector2.ZERO)
	var out := g.add_node("output", Vector2.ZERO)
	g.connect_pins(on_play, "fire", seq, "next")
	g.connect_pins(seq, "picked", loop, "play")
	g.connect_pins(seq, "clip", loop, "clip")
	g.connect_pins(loop, "audio", out, "audio")
	g.connect_pins(input, "value", out, "finish")
	check("Finish wires compile", g.compile(), str(g.get_diagnostics()))
	var at := int(rate * 0.3)
	var frames := g.render_voice({}, int(rate * 2.0), [{"frame": at, "input": "stop", "value": true}])
	var fade := int(rate * 0.010)
	check("Finish ends a looping voice", frames.size() >= at + fade and frames.size() <= at + fade + 256, "%d frames, expected about %d" % [frames.size(), at + fade])
	var tail := 0.0
	for i in range(maxi(0, frames.size() - 16), frames.size()):
		tail = maxf(tail, absf(frames[i].x))
	var body := 0.0
	for i in range(at - 2000, at - 1000):
		body = maxf(body, absf(frames[i].x))
	check("and fades out instead of clicking", body > 0.1 and tail < body * 0.05, "body %.3f, last samples %.4f" % [body, tail])


func _graph_wide_fire() -> void:
	var g := _click_graph(true)
	g.set_inspect(true)
	var players := []
	for i in 2:
		var p := AudioStreamPlayer.new()
		p.stream = g
		add_child(p)
		p.play()
		players.append(p)
	await wait_seconds(0.2)
	var before := _triggers(g)
	g.fire("hit")
	await wait_seconds(0.2)
	var after := _triggers(g)
	check("graph.fire() reaches every playing voice", before.size() == 2 and after.size() == 2 and after[0] > before[0] and after[1] > before[1], "%s -> %s" % [before, after])
	var pb: WaveGraphPlayback = players[1].get_stream_playback()
	pb.fire("hit")
	await wait_seconds(0.2)
	var single := _triggers(g)
	check("playback.fire() reaches only that voice", single[0] == after[0] and single[1] > after[1], "%s -> %s" % [after, single])
	for p: AudioStreamPlayer in players:
		p.stop()


func _triggers(g: WaveGraph) -> Array:
	var out := []
	for v: Dictionary in g.get_voice_trace():
		if v.state == "playing":
			out.append(v.triggers)
	return out


func _live_inspection() -> void:
	var peaks := WaveGraph.get_clip_peaks(LOOP, 32)
	check("clip peaks for the editor's waveform", peaks.size() == 32 and peaks[5] > 0.1, str(peaks.slice(0, 4)))
	var g := _click_graph(true)
	g.set_inspect(true)
	var player := AudioStreamPlayer.new()
	player.stream = g
	add_child(player)
	player.play()
	check("the scope reads without a voice", g.get_scope(64).size() == 64)
	player.stop()


func _laser_example() -> void:
	var g: WaveGraph = load("res://examples/laser/laser.wavegraph")
	check("the laser example compiles", g.compile(), str(g.get_diagnostics()))
	var shots := [int(rate * 0.1), int(rate * 0.6)]
	var f := g.render_voice({"charge": 0.5}, int(rate * 1.2), shots.map(func(at: int) -> Dictionary: return {"frame": at, "input": "fire", "value": true}))
	check("one held voice plays every shot", f.size() == int(rate * 1.2), "%d frames" % f.size())
	var level := func(a: float, b: float) -> float:
		var p := 0.0
		for i in range(int(a * rate), int(b * rate)):
			p = maxf(p, absf(f[i].x))
		return p
	check("silent before the first shot", level.call(0.0, 0.09) < 0.001, "%.4f" % level.call(0.0, 0.09))
	check("each shot is loud", level.call(0.1, 0.2) > 0.1 and level.call(0.6, 0.7) > 0.1, "%.2f, %.2f" % [level.call(0.1, 0.2), level.call(0.6, 0.7)])
	var early := WGTest.measure_frequency(f, 0, int(rate * 0.105), int(rate * 0.125), rate)
	var late := WGTest.measure_frequency(f, 0, int(rate * 0.25), int(rate * 0.3), rate)
	check("each shot sweeps down (zero-crossing rate falls)", early > late * 1.3, "%.0f then %.0f crossings/s" % [early, late])
