extends Node
## Phase 0, step 1: a finite silent WaveGraph plays and stops without errors.
## Run: godot --path demo res://tests/step1_silent.tscn
## Prints STEP1 RESULT: PASS or FAIL and exits with code 0 or 1.

const LENGTH_S := 0.5
const TIMEOUT_S := 3.0


func _ready() -> void:
	var stream := WaveGraphReference.new()
	stream.length_seconds = LENGTH_S
	stream.delay_mix = 0.0 # step 1 is a plain finite stream, no tail

	var player := AudioStreamPlayer.new()
	player.stream = stream
	add_child(player)

	var finished := [false]
	player.finished.connect(func() -> void: finished[0] = true)

	var start_ms := Time.get_ticks_msec()
	player.play()

	var timer := get_tree().create_timer(TIMEOUT_S)
	while not finished[0] and timer.time_left > 0.0:
		await get_tree().process_frame

	var elapsed := (Time.get_ticks_msec() - start_ms) / 1000.0
	var frames := stream.get_frames_mixed()
	var expected_frames := int(LENGTH_S * AudioServer.get_mix_rate())

	var checks := {
		"finished signal fired": finished[0],
		"player stopped": not player.playing,
		"all frames mixed": frames == expected_frames,
		# The driver mixes up to a buffer ahead, so finished can come a little early.
		"length about right": elapsed > LENGTH_S - 0.1 and elapsed < LENGTH_S + 0.5,
	}

	var ok := true
	for name: String in checks:
		print("STEP1 %s: %s" % [name, "ok" if checks[name] else "FAILED"])
		ok = ok and checks[name]
	print("STEP1 frames_mixed=%d expected=%d elapsed=%.3fs mix_rate=%d" % [frames, expected_frames, elapsed, AudioServer.get_mix_rate()])
	print("STEP1 RESULT: %s" % ("PASS" if ok else "FAIL"))
	get_tree().quit(0 if ok else 1)
