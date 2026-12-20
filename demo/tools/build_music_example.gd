extends SceneTree
## Writes examples/music/music.wavemusic through the WaveGraphMusic API:
## godot --headless --path demo -s res://tools/build_music_example.gd
## The stems come from tools/make_music_sounds.py (120 BPM, 4/4, two-bar loops).

const S := "res://examples/music/sounds/"


func _init() -> void:
	var m := WaveGraphMusic.new()
	m.bpm = 120.0
	m.beats_per_bar = 4
	m.random_seed = 0 # a new order of explore segments each run

	m.add_parameter("intensity", 0.3, 0.0, 1.0)
	m.set_parameter_property("intensity", "smoothing_ms", 400.0)

	for seg in ["explore_a", "explore_b"]:
		var b := "_b" if seg == "explore_b" else ""
		m.add_segment(seg, 2)
		m.add_stem(seg, "pad", S + "explore_pad%s.wav" % b)
		m.add_stem(seg, "bass", S + "explore_bass%s.wav" % b)
		m.add_stem(seg, "drums", S + "explore_drums.wav")
		# Vertical layer: drums come in as intensity rises past 0.2, full at 0.6.
		m.set_stem_property(seg, "drums", "param", "intensity")
		m.set_stem_property(seg, "drums", "curve", [[0.2, 0.0], [0.6, 1.0]])
	m.add_segment("combat", 2)
	m.add_stem("combat", "bass", S + "combat_bass.wav")
	m.add_stem("combat", "drums", S + "combat_drums.wav")
	m.add_stem("combat", "lead", S + "combat_lead.wav")
	m.set_stem_property("combat", "lead", "param", "intensity")
	m.set_stem_property("combat", "lead", "curve", [[0.0, 0.25], [1.0, 1.0]])
	m.add_marker("combat", "half", 4.0)
	m.add_segment("fill", 1)
	m.add_stem("fill", "snare", S + "fill.wav")

	m.add_state("explore")
	m.set_state_property("explore", "mode", "random")
	m.add_to_playlist("explore", "explore_a")
	m.add_to_playlist("explore", "explore_b")
	m.add_state("combat")
	m.add_to_playlist("combat", "combat")
	m.add_state("silence") # no playlist: the music fades out and the clock stops
	m.initial_state = "explore"

	var t := m.add_transition("explore", "combat") # on the next bar, through a drum fill
	m.set_transition_property(t, "sync", "bar")
	m.set_transition_property(t, "bridge", "fill")
	t = m.add_transition("combat", "explore") # at the half-way marker or the end, with a short fade
	m.set_transition_property(t, "sync", "marker")
	m.set_transition_property(t, "marker", "half")
	m.set_transition_property(t, "fade_out_ms", 250.0)
	t = m.add_transition("*", "silence")
	m.set_transition_property(t, "sync", "beat")
	m.set_transition_property(t, "fade_out_ms", 2000.0)
	t = m.add_transition("silence", "*")
	m.set_transition_property(t, "sync", "immediate")
	m.set_transition_property(t, "fade_in_ms", 500.0)

	m.add_stinger("hit", S + "stinger_hit.wav")
	m.set_stinger_property("hit", "sync", "beat")
	m.set_stinger_property("hit", "volume_db", -3.0)
	m.add_stinger("victory", S + "stinger_victory.wav")
	m.set_stinger_property("victory", "sync", "bar")

	var err := ResourceSaver.save(m, "res://examples/music/music.wavemusic")
	print("wrote examples/music/music.wavemusic: ", error_string(err), " diagnostics: ", m.get_diagnostics())
	quit()
