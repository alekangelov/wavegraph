extends WGTest
## Phase 0, step 7: stress. 16 players x 4 voices for 60 seconds: staggered
## plays for the first half, simultaneous bursts for the second, with speed
## changing every frame. Run with an audit build (scons audit=yes) to count
## allocations inside the audio callback; the count must stay at zero.
## Pass `-- --stress-seconds=N` to change the duration.
##
## Recorded as the regression baseline: callbacks, frames, total and maximum
## callback time, the share of real time spent mixing, and frame times.

const PLAYERS := 16
const POLYPHONY := 4

var seconds := 60.0
var use_graph := false # step7_stress_graph runs the same load on the node-based WaveGraph


func _ready() -> void:
	test_name = "STEP7"
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--stress-seconds="):
			seconds = float(arg.get_slice("=", 1))

	var stats := WaveGraph.get_mix_stats()
	if stats.audit:
		await _positive_control()

	var gravel := ["res://tests/fixtures/tone_gravel_300hz.wav", "res://sounds/gravel_1.wav", "res://sounds/gravel_2.wav"]
	var concrete := ["res://tests/fixtures/tone_concrete_500hz.wav", "res://sounds/concrete_1.wav"]
	var g: AudioStream
	if use_graph:
		var graph := WGFixtures.footstep_graph(gravel, concrete, 7)
		check("graph compiles", graph.compile(), str(graph.get_diagnostics()))
		g = graph
	else:
		var ref := WGFixtures.footstep_reference(gravel, concrete, 7)
		check("graph prepares", ref.prepare())
		g = ref

	var players: Array[AudioStreamPlayer] = []
	for i in PLAYERS:
		var p := AudioStreamPlayer.new()
		p.stream = g
		p.max_polyphony = POLYPHONY
		p.volume_db = -24.0
		add_child(p)
		players.append(p)

	WaveGraph.reset_mix_stats()
	var memory_before := OS.get_static_memory_usage()
	var start := Time.get_ticks_msec()
	var next_play := PackedFloat64Array()
	next_play.resize(PLAYERS)
	for i in PLAYERS:
		next_play[i] = i * 0.25 / PLAYERS
	var next_burst := seconds * 0.5
	var plays := 0
	var worst_frame_ms := 0.0
	var last := start

	while true:
		await get_tree().process_frame
		var now := Time.get_ticks_msec()
		worst_frame_ms = maxf(worst_frame_ms, now - last)
		last = now
		var t := (now - start) / 1000.0
		if t >= seconds:
			break
		for i in PLAYERS:
			players[i].set("parameters/speed", 0.5 + 0.5 * sin(t * 3.0 + i))
		if t < seconds * 0.5:
			# Staggered: each player steps every 250 ms, offset from the others.
			for i in PLAYERS:
				if t >= next_play[i]:
					players[i].set("parameters/surface", (plays + i) % 2)
					players[i].play()
					plays += 1
					next_play[i] += 0.25
		elif t >= next_burst:
			# Bursts: every player fires all four voices in the same frame.
			for p in players:
				for k in POLYPHONY:
					p.set("parameters/surface", k % 2)
					p.play()
					plays += 1
			next_burst += 1.0

	stats = WaveGraph.get_mix_stats()
	var wall := (Time.get_ticks_msec() - start) / 1000.0
	for p in players:
		p.stop()
	await wait_seconds(0.5)
	var memory_after := OS.get_static_memory_usage()

	var trace: Array = g.get_voice_trace()
	var stuck := trace.filter(func(v: Dictionary) -> bool: return v.state == "playing" or v.state == "free")
	var mix_share: float = stats.seconds_total / maxf(wall, 0.001)
	var block_us := 1e6 * 512.0 / AudioServer.get_mix_rate()

	print("STEP7 BASELINE engine=%s plays=%d callbacks=%d frames=%d mix_time=%.3fs (%.2f%% of real time) max_callback=%.1fus worst_frame=%.1fms audit=%s allocations=%d memory_delta=%d bytes" % [
		"graph" if use_graph else "reference", plays, stats.calls, stats.frames, stats.seconds_total, mix_share * 100.0, stats.max_call_us, worst_frame_ms, stats.audit, stats.allocations, memory_after - memory_before])

	check("voices were started", plays > PLAYERS * seconds, str(plays))
	check("the callback ran throughout", stats.calls > 0 and stats.frames > 0)
	if stats.audit:
		check("zero allocations inside the callback", stats.allocations == 0, str(stats.allocations))
	else:
		print("STEP7 note: not an audit build; allocation count not checked")
	check_time("mixing uses a small share of real time", mix_share, 0.25, "%.2f%%" % (mix_share * 100.0))
	check_time("no single callback took a whole buffer's time", stats.max_call_us, block_us, "%.1f us (buffer %.0f us)" % [stats.max_call_us, block_us], true)
	check("no voice is left playing after stop", stuck.is_empty(), "%d stuck" % stuck.size())
	check("memory returns to its starting level", absi(memory_after - memory_before) < 1024 * 1024, "%d bytes" % (memory_after - memory_before))
	await wait_seconds(0.2)
	finish()


func _positive_control() -> void:
	# The audit must catch a deliberate allocation, or a zero count means nothing.
	var g := WaveGraphReference.new()
	g.length_seconds = 0.3
	var p := AudioStreamPlayer.new()
	p.stream = g
	add_child(p)
	WaveGraph.reset_mix_stats()
	WaveGraph.set_audit_force_allocation(true)
	p.play()
	await wait_seconds(0.5)
	WaveGraph.set_audit_force_allocation(false)
	var caught: int = WaveGraph.get_mix_stats().allocations
	check("audit catches a deliberate allocation", caught > 0, "%d counted" % caught)
	p.queue_free()
