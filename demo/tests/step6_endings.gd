extends WGTest
## Phase 0, step 6: clean endings. A voice lives while its clip plays, while
## an event is still scheduled, and while the Delay's tail rings out; it ends
## when all three are clear. Stop and stealing cancel pending events.
##
## Godot's `finished` signal is checked separately: it fires on every frame in
## which at least one voice of the player ended, not once after the last voice.
## `playing` turns false only after the last voice ends.

const SHORT := "res://tests/fixtures/sine_mono_48k.wav"


func _ready() -> void:
	test_name = "STEP6"
	await _natural_end()
	await _event_delayed_past_silence()
	await _delay_tail_with_player()
	await _manual_stop_cancels_pending()
	await _stealing_cancels_pending()
	_playback_stop()
	await _finished_signal()
	await wait_seconds(0.2)
	finish()


func _graph(start_delay_ms := 0.0, delay_mix := 0.0) -> WaveGraphReference:
	var g := WaveGraphReference.new()
	var clips: Array[AudioStream] = [load(SHORT)]
	g.surface_0_clips = clips
	g.pitch_variation = 0.0
	g.start_delay_ms = start_delay_ms
	g.delay_ms = 100.0
	g.delay_mix = delay_mix
	g.prepare()
	return g


func _player(g: WaveGraphReference, polyphony := 4) -> AudioStreamPlayer:
	var p := AudioStreamPlayer.new()
	p.stream = g
	p.max_polyphony = polyphony
	add_child(p)
	return p


func _wait_state(g: WaveGraphReference, index: int, wanted: String, timeout := 5.0) -> Dictionary:
	var deadline := Time.get_ticks_msec() + int(timeout * 1000)
	while Time.get_ticks_msec() < deadline:
		var t: Array = g.get_voice_trace()
		if t.size() > index and t[index].state == wanted:
			return t[index]
		await get_tree().process_frame
	var t: Array = g.get_voice_trace()
	return t[index] if t.size() > index else {}


func _natural_end() -> void:
	var g := _graph()
	var p := _player(g)
	p.play()
	var v := await _wait_state(g, 0, "ended")
	check("natural end", v.get("state") == "ended" and v.frames_mixed == v.clip_frames, str(v.get("state")))
	await get_tree().process_frame
	await get_tree().process_frame
	check("player stops after the natural end", not p.playing)
	p.queue_free()


func _event_delayed_past_silence() -> void:
	# The clip is scheduled 600 ms after play(); the voice must stay alive in
	# silence until then, play the clip, then end.
	var g := _graph(600.0)
	var p := _player(g)
	p.play()
	await wait_seconds(0.3)
	var early: Dictionary = g.get_voice_trace()[0]
	check("voice waits through the scheduled delay", early.state == "playing" and p.playing and early.peak == 0.0, "%s, peak %.3f" % [early.state, early.peak])
	var v := await _wait_state(g, 0, "ended")
	var rate := AudioServer.get_mix_rate()
	var expected: int = v.clip_frames + int(0.6 * rate)
	check("delayed event plays, then the voice ends", v.state == "ended" and v.peak > 0.4 and absi(v.frames_mixed - expected) <= 1, "%d frames, expected %d" % [v.frames_mixed, expected])
	p.queue_free()


func _delay_tail_with_player() -> void:
	var g := _graph(0.0, 0.5)
	var p := _player(g)
	p.play()
	var v := await _wait_state(g, 0, "ended")
	var tail := int(0.1 * AudioServer.get_mix_rate())
	check("voice ends after the delay tail", v.state == "ended" and v.frames_mixed == v.clip_frames + tail, "%d frames, expected %d" % [v.frames_mixed, v.clip_frames + tail])
	p.queue_free()


func _manual_stop_cancels_pending() -> void:
	var g := _graph(800.0)
	var p := _player(g)
	p.play()
	await wait_seconds(0.2)
	p.stop()
	await wait_seconds(1.0) # past the scheduled start
	var v: Dictionary = g.get_voice_trace()[0]
	check("stop() ends a voice with a pending event", v.state == "cut" and not p.playing, v.state)
	check("the pending event never fires", v.peak == 0.0, "peak %.3f" % v.peak)
	p.queue_free()


func _stealing_cancels_pending() -> void:
	var g := _graph(800.0)
	var p := _player(g, 1)
	p.play()
	await wait_seconds(0.1)
	p.play() # steals the first voice while its clip is still scheduled
	await wait_seconds(1.0)
	var v: Dictionary = g.get_voice_trace()[0]
	check("a stolen voice with a pending event ends", v.state == "cut", v.state)
	check("its pending event never fires", v.peak == 0.0, "peak %.3f" % v.peak)
	p.stop()
	p.queue_free()


func _playback_stop() -> void:
	# Calling stop() on the playback itself (not through a player).
	var g := _graph(0.0, 0.5)
	var pb := g.instantiate_playback()
	pb.start(0.0)
	pb.mix_audio(1.0, 512)
	pb.stop()
	var after := pb.mix_audio(1.0, 512)
	var v: Dictionary = g.get_voice_trace()[0]
	check("playback.stop() ends at once, tail included", v.state == "stopped" and after.is_empty() and not pb.is_playing(), v.state)


func _finished_signal() -> void:
	# Three overlapping voices that end at different times.
	var g := _graph()
	var p := _player(g)
	var count := [0]
	var playing_at_signal := []
	p.finished.connect(func() -> void:
		count[0] += 1
		playing_at_signal.append(p.playing))
	for i in 3:
		p.play()
		await wait_seconds(0.3)
	var deadline := Time.get_ticks_msec() + 5000
	while p.playing and Time.get_ticks_msec() < deadline:
		await get_tree().process_frame
	await wait_seconds(0.1)
	print("STEP6 finished fired %d times; playing at each: %s" % [count[0], playing_at_signal])
	check("finished fires once per voice ending (Godot behavior)", count[0] == 3, "%d times" % count[0])
	check("playing is false only after the last voice", playing_at_signal == [true, true, false], str(playing_at_signal))
	p.queue_free()
