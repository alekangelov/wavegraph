extends WGTest
## Phase 0, step 2: WAV clips play with the right duration, pitch and channels
## at the output rate, and unusable clips are reported before playback.
## Run at 44.1 kHz and again at 48 kHz output (see run_tests).

const FIXTURES := ["sine_mono_44k", "sine_stereo_44k", "sine_mono_48k", "sine_stereo_48k"]
const SECONDS := 2.0


func _ready() -> void:
	test_name = "STEP2"
	var rate := AudioServer.get_mix_rate()

	for fixture: String in FIXTURES:
		var path := "res://tests/fixtures/%s.wav" % fixture
		# Imported (Godot's default import compresses to QOA) and raw 16-bit PCM.
		var sources := {
			"imported": load(path),
			"pcm": AudioStreamWAV.load_from_file(ProjectSettings.globalize_path(path)),
		}
		for kind: String in sources:
			_check_clip("%s/%s" % [fixture, kind], sources[kind], fixture.contains("stereo"), rate)

	_check_rejects()
	await _check_player(rate)
	finish()


func _check_clip(label: String, clip: AudioStream, stereo: bool, rate: float) -> void:
	var stream := WaveGraphReference.new()
	stream.pitch_variation = 0.0 # steps 2-4 test playback, not variation
	stream.delay_mix = 0.0
	var clips: Array[AudioStream] = [clip]
	stream.surface_0_clips = clips
	check(label + " prepares", stream.prepare(), str(stream.get_prepare_errors()))

	var expected := int(round(SECONDS * rate))
	var frames := stream.get_prepared_frames(0, 0)
	check(label + " duration", absi(frames - expected) <= 4, "%d frames, expected %d" % [frames, expected])

	var out := render(stream, expected + 2000)
	check(label + " plays to the end", absi(out.size() - expected) <= 4, "%d frames" % out.size())

	var a := int(0.25 * rate)
	var b := int(1.75 * rate)
	var left := measure_frequency(out, 0, a, b, rate)
	var right := measure_frequency(out, 1, a, b, rate)
	var want_right := 660.0 if stereo else 440.0
	check(label + " pitch", absf(left - 440.0) < 2.0 and absf(right - want_right) < 2.0, "L %.1f Hz, R %.1f Hz" % [left, right])
	var p := peak(out)
	check(label + " level", p > 0.45 and p < 0.56, "peak %.3f" % p)


func _check_rejects() -> void:
	var stream := WaveGraphReference.new()
	stream.pitch_variation = 0.0 # steps 2-4 test playback, not variation
	stream.delay_mix = 0.0
	var clips: Array[AudioStream] = [AudioStreamGenerator.new()]
	stream.surface_0_clips = clips
	var ok := stream.prepare()
	var errors := stream.get_prepare_errors()
	check("endless stream is rejected before playback", not ok and errors.size() == 1, str(errors))


func _check_player(rate: float) -> void:
	var stream := WaveGraphReference.new()
	stream.pitch_variation = 0.0 # steps 2-4 test playback, not variation
	stream.delay_mix = 0.0
	var clips: Array[AudioStream] = [load("res://tests/fixtures/sine_stereo_48k.wav")]
	stream.surface_0_clips = clips
	stream.prepare()

	var player := AudioStreamPlayer.new()
	player.stream = stream
	add_child(player)
	var finished := [false]
	player.finished.connect(func() -> void: finished[0] = true)
	player.play()

	var deadline := Time.get_ticks_msec() + 4000
	while not finished[0] and Time.get_ticks_msec() < deadline:
		await get_tree().process_frame

	var expected := int(round(SECONDS * rate))
	check("player finishes", finished[0])
	check("player mixed the whole clip", absi(stream.get_frames_mixed() - expected) <= 4, "%d frames" % stream.get_frames_mixed())
