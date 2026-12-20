extends WGTest
## Phase 0, step 3: voices overlap with independent cursors. Four long clips
## play together to the end; a fifth play() cuts the oldest voice, because
## Godot stops stream_playbacks[0] when Max Polyphony is exceeded.

const CLIP := "res://tests/fixtures/tone_gravel_300hz.wav"


func _ready() -> void:
	test_name = "STEP3"
	var stream := WaveGraphReference.new()
	stream.pitch_variation = 0.0 # steps 2-4 test playback, not variation
	stream.delay_mix = 0.0
	var clips: Array[AudioStream] = [load(CLIP)]
	stream.surface_0_clips = clips
	stream.prepare()

	var player := AudioStreamPlayer.new()
	player.stream = stream
	player.max_polyphony = 4
	add_child(player)

	# Four overlapping voices.
	for i in 4:
		player.play()
		await wait_seconds(0.05)
	await _wait_until_quiet(stream)
	var trace: Array = stream.get_voice_trace()
	check("four voices traced", trace.size() == 4, str(trace.size()))
	for v: Dictionary in trace:
		check("voice %d played to the end" % v.id, v.state == "ended" and v.frames_mixed == v.clip_frames, "%s, %d of %d frames" % [v.state, v.frames_mixed, v.clip_frames])

	# A fifth voice steals the oldest.
	stream.clear_voice_trace()
	for i in 5:
		player.play()
		await wait_seconds(0.05)
	await _wait_until_quiet(stream)
	trace = stream.get_voice_trace()
	check("five voices traced", trace.size() == 5, str(trace.size()))
	if trace.size() == 5:
		var first: Dictionary = trace[0]
		check("oldest voice is cut", first.state == "cut" and first.frames_mixed < first.clip_frames, "%s, %d of %d frames" % [first.state, first.frames_mixed, first.clip_frames])
		for i in range(1, 5):
			var v: Dictionary = trace[i]
			check("voice %d played to the end" % v.id, v.state == "ended" and v.frames_mixed == v.clip_frames, "%s, %d of %d frames" % [v.state, v.frames_mixed, v.clip_frames])
	finish()


func _wait_until_quiet(stream: WaveGraphReference, timeout := 6.0) -> void:
	var deadline := Time.get_ticks_msec() + int(timeout * 1000)
	while Time.get_ticks_msec() < deadline:
		await get_tree().process_frame
		var busy := false
		for v: Dictionary in stream.get_voice_trace():
			busy = busy or v.state == "playing" or v.state == "free"
		if not busy:
			return
