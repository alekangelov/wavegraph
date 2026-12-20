extends WGTest
## Phase 0, step 4: the two-surface test. Gravel at speed 0.2, then concrete
## 120 ms later at speed 0.8. Both voices stay audible; the first keeps its
## gravel clip while both voices' gain moves toward the new speed.

func _ready() -> void:
	test_name = "STEP4"
	var stream := WaveGraphReference.new()
	stream.pitch_variation = 0.0 # steps 2-4 test playback, not variation
	stream.delay_mix = 0.0
	var gravel: Array[AudioStream] = [load("res://tests/fixtures/tone_gravel_300hz.wav")]
	var concrete: Array[AudioStream] = [load("res://tests/fixtures/tone_concrete_500hz.wav")]
	stream.surface_0_clips = gravel
	stream.surface_1_clips = concrete
	stream.prepare()

	var steps := AudioStreamPlayer.new()
	steps.stream = stream
	steps.max_polyphony = 4
	add_child(steps)

	check("player exposes parameters/surface", "parameters/surface" in _property_names(steps))
	check("player exposes parameters/speed", "parameters/speed" in _property_names(steps))

	_play_step(steps, 0, 0.2)
	await wait_seconds(0.12)
	var before: Dictionary = stream.get_voice_trace()[0]
	check("gravel voice starts at its speed", is_equal_approx(before.speed_start, 0.2) and absf(before.gain - _gain(0.2)) < 0.01, "gain %.3f" % before.gain)

	_play_step(steps, 1, 0.8)
	await wait_seconds(0.15) # well past the 20 ms ramp

	var trace: Array = stream.get_voice_trace()
	check("two voices", trace.size() == 2, str(trace.size()))
	if trace.size() == 2:
		var a: Dictionary = trace[0]
		var b: Dictionary = trace[1]
		print("STEP4 voice 0: ", a)
		print("STEP4 voice 1: ", b)
		check("both voices still playing", a.state == "playing" and b.state == "playing")
		check("first voice keeps gravel", a.surface == 0 and a.clip_index == 0)
		check("second voice plays concrete", b.surface == 1 and b.clip_index == 0)
		check("first voice logs its starting speed", is_equal_approx(a.speed_start, 0.2))
		check("first voice follows the new speed", is_equal_approx(a.speed_target, 0.8) and absf(a.gain - _gain(0.8)) < 0.01, "gain %.3f" % a.gain)
		check("second voice starts at its speed", is_equal_approx(b.speed_start, 0.8) and absf(b.gain - _gain(0.8)) < 0.01, "gain %.3f" % b.gain)
	check("player reports the latest surface", steps.get("parameters/surface") == 1)
	steps.stop()
	await wait_seconds(0.1)
	var stopped: Array = stream.get_voice_trace().map(func(v: Dictionary) -> String: return v.state)
	# Godot fades and deletes voices on stop() without calling the stream's _stop(),
	# exactly as it does for polyphony stealing, so both are traced as "cut".
	check("player.stop() ends every voice", stopped == ["cut", "cut"], str(stopped))
	finish()


func _play_step(steps: AudioStreamPlayer, surface: int, speed: float) -> void:
	steps.set("parameters/surface", surface)
	steps.set("parameters/speed", clampf(speed, 0.0, 1.0))
	steps.play()


func _gain(speed: float) -> float:
	return 0.25 + 0.75 * speed


func _property_names(o: Object) -> Array:
	return o.get_property_list().map(func(p: Dictionary) -> String: return p.name)
