extends WGTest
## Phase 0, step 5: the fixed graph. On Play picks a weighted clip and a seeded
## pitch offset; Play Clip reads both; Gain; a short Delay; Output.
## Same seed and same events give the same picks and the same audio.
## No-repeat history lives on the graph resource (shared by its players);
## a duplicated resource (Local to Scene) keeps its own.

const SINE := "res://tests/fixtures/sine_mono_48k.wav"
const GRAVEL := "res://tests/fixtures/tone_gravel_300hz.wav"
const CONCRETE := "res://tests/fixtures/tone_concrete_500hz.wav"


func _ready() -> void:
	test_name = "STEP5"
	_selection_rules()
	_determinism()
	_shared_history()
	_delay_tail()
	await _players_same_seed()
	await wait_seconds(0.2) # let the audio server release stopped voices before exit
	finish()


func _graph(clips_0: Array, clips_1: Array, seed := 1234) -> WaveGraphReference:
	var g := WaveGraphReference.new()
	var a: Array[AudioStream] = []
	for p in clips_0:
		a.append(p if p is AudioStream else load(p))
	var b: Array[AudioStream] = []
	for p in clips_1:
		b.append(p if p is AudioStream else load(p))
	g.surface_0_clips = a
	g.surface_1_clips = b
	g.random_seed = seed
	g.prepare()
	return g


func _selection_rules() -> void:
	var g := _graph([SINE, SINE, SINE], [])

	g.no_repeat = 1
	var picks := g.simulate_picks(0, 500)
	var repeats := 0
	for i in range(1, picks.size()):
		repeats += int(picks[i] == picks[i - 1])
	check("no immediate repeats with three clips", repeats == 0, "%d repeats" % repeats)
	check("every clip gets picked", 0 in picks and 1 in picks and 2 in picks)

	g.surface_0_weights = PackedFloat32Array([1.0, 0.0, 1.0])
	picks = g.simulate_picks(0, 300)
	check("zero-weight clip is skipped", not (1 in picks))

	g.surface_0_weights = PackedFloat32Array([0.0, 1.0, 0.0])
	picks = g.simulate_picks(0, 20)
	check("a single eligible clip may repeat", Array(picks).all(func(i: int) -> bool: return i == 1), str(picks))

	g.surface_0_weights = PackedFloat32Array([1.0, 1.0, 0.0])
	g.no_repeat = 2
	picks = g.simulate_picks(0, 40)
	var alternates := true
	for i in range(1, picks.size()):
		alternates = alternates and picks[i] != picks[i - 1]
	check("a window larger than the set releases the oldest exclusion", alternates, str(picks.slice(0, 8)))

	g.surface_0_weights = PackedFloat32Array([0.0, 0.0, 0.0])
	picks = g.simulate_picks(0, 3)
	check("all-zero weights cannot pick", picks == PackedInt32Array([-1, -1, -1]), str(picks))

	g.surface_0_weights = PackedFloat32Array([3.0, 1.0, 0.0])
	g.no_repeat = 0
	picks = g.simulate_picks(0, 4000)
	var share := float(Array(picks).count(0)) / picks.size()
	check("weights set the odds", absf(share - 0.75) < 0.03, "clip 0 picked %.1f%% (expected 75%%)" % (share * 100.0))

	var broken := _graph([AudioStreamGenerator.new()], [])
	picks = broken.simulate_picks(0, 2)
	check("a set whose clips all failed cannot pick", picks == PackedInt32Array([-1, -1]))


func _determinism() -> void:
	var g := _graph([SINE, SINE, SINE], [SINE, SINE], 777)
	var first := g.simulate_picks(0, 50)
	g.reset_random()
	check("same seed, same picks", g.simulate_picks(0, 50) == first)
	g.random_seed = 778
	check("another seed, other picks", g.simulate_picks(0, 50) != first)

	# Same seed renders bit-identical audio, including the pitch offset.
	g.random_seed = 777
	g.pitch_variation = 2.0
	var a := render(g, 200000)
	g.reset_random()
	var b := render(g, 200000)
	check("same seed, identical audio", a == b and a.size() > 0, "%d frames" % a.size())
	var c := render(g, 200000) # the sequence moves on
	check("the next play differs", c != a)


func _shared_history() -> void:
	# Two players sharing one resource share its history: with two clips and
	# no_repeat 1, consecutive plays alternate even across players.
	var shared := _graph([SINE, SINE], [], 42)
	var picks := shared.simulate_picks(0, 6)
	var alternates := true
	for i in range(1, picks.size()):
		alternates = alternates and picks[i] != picks[i - 1]
	check("shared history alternates across plays", alternates, str(picks))

	# A duplicate (what Local to Scene makes per instance) keeps its own history.
	var copy: WaveGraphReference = shared.duplicate()
	copy.prepare()
	copy.reset_random()
	shared.reset_random()
	render(shared, 10) # advance only the original
	var original_next := shared.simulate_picks(0, 6)
	var copy_next := copy.simulate_picks(0, 6)
	check("a duplicated graph keeps its own history", copy_next != original_next, "%s vs %s" % [copy_next, original_next])


func _delay_tail() -> void:
	var g := _graph([SINE], [])
	g.pitch_variation = 0.0
	g.delay_ms = 100.0
	g.delay_mix = 0.5
	var rate := AudioServer.get_mix_rate()
	var clip_frames := g.get_prepared_frames(0, 0)
	var tail := int(0.1 * rate)
	var out := render(g, clip_frames + tail + 5000)
	check("voice lasts clip + delay tail", out.size() == clip_frames + tail, "%d frames, expected %d" % [out.size(), clip_frames + tail])
	var echo := peak(out.slice(clip_frames + 10, clip_frames + tail - 10))
	check("the tail carries the echo", echo > 0.2 and echo < 0.3, "tail peak %.3f" % echo)


func _players_same_seed() -> void:
	# Real players: the same seed and play sequence give the same voice trace.
	var runs := []
	for run in 2:
		var g := _graph([GRAVEL, GRAVEL, GRAVEL], [CONCRETE, CONCRETE], 99)
		var steps := AudioStreamPlayer.new()
		steps.stream = g
		steps.max_polyphony = 16
		add_child(steps)
		for i in 10:
			steps.set("parameters/surface", i % 2)
			steps.play()
		await get_tree().process_frame
		runs.append(g.get_voice_trace().map(func(v: Dictionary) -> Array: return [v.surface, v.clip_index, snappedf(v.pitch_semitones, 0.0001)]))
		steps.stop()
		steps.queue_free()
	check("players with the same seed pick the same clips and pitches", runs[0] == runs[1] and runs[0].size() == 10, str(runs[0].slice(0, 4)))
	var pitches: Array = runs[0].map(func(v: Array) -> float: return v[2])
	check("pitch offsets stay within the variation", pitches.all(func(p: float) -> bool: return absf(p) <= 1.0) and pitches.max() != pitches.min(), str(pitches.slice(0, 4)))
