extends SceneTree
## Writes the mixing files that the tests and WaveGraph Studio read, with
## Godot's own saver (so they are exactly what Godot writes):
##   res://default_bus_layout.tres          the demo's buses
##   res://examples/mixing/mix_settings.tres the mixing example's settings
##   res://tests/fixtures/tres/*.tres        values that stress the text format
## Run: godot --headless --path demo -s res://tests/fixtures/make_mix_files.gd


func _init() -> void:
	_bus_layout()
	_settings()
	_fixtures()
	print("mix files written")
	quit()


func _add_bus(bus_name: String, send: String, volume_db: float) -> int:
	AudioServer.add_bus()
	var idx := AudioServer.bus_count - 1
	AudioServer.set_bus_name(idx, bus_name)
	AudioServer.set_bus_send(idx, send)
	AudioServer.set_bus_volume_db(idx, volume_db)
	return idx


func _bus_layout() -> void:
	while AudioServer.bus_count > 1:
		AudioServer.remove_bus(AudioServer.bus_count - 1)
	AudioServer.set_bus_volume_db(0, 0.0)
	var sfx := _add_bus("SFX", "Master", 0.0)
	var limiter := AudioEffectLimiter.new()
	limiter.ceiling_db = -1.0
	AudioServer.add_bus_effect(sfx, limiter)
	var weapons := _add_bus("Weapons", "SFX", -3.0)
	var comp := AudioEffectCompressor.new()
	comp.threshold = -12.0
	comp.ratio = 3.0
	AudioServer.add_bus_effect(weapons, comp)
	_add_bus("Foley", "SFX", -6.0)
	_add_bus("Ambience", "SFX", -9.0)
	_add_bus("UI", "Master", -8.0)
	var music := _add_bus("Music", "Master", -5.0)
	var lp := AudioEffectLowPassFilter.new()
	lp.cutoff_hz = 20000.0
	AudioServer.add_bus_effect(music, lp)
	AudioServer.set_bus_effect_enabled(music, 0, false) # the Underwater snapshot switches it on
	var dialogue := _add_bus("Dialogue", "Master", -2.0)
	var de := AudioEffectCompressor.new()
	de.threshold = -18.0
	de.ratio = 2.0
	AudioServer.add_bus_effect(dialogue, de)
	var reverb := _add_bus("Reverb", "Master", -10.0)
	var rv := AudioEffectReverb.new()
	rv.room_size = 0.6
	rv.wet = 1.0
	rv.dry = 0.0
	AudioServer.add_bus_effect(reverb, rv)
	ResourceSaver.save(AudioServer.generate_bus_layout(), "res://default_bus_layout.tres")


func _settings() -> void:
	var s := WaveGraphMixSettings.new()
	s.categories = {
		"dialogue": {"max_voices": 1, "steal": "refuse_new", "hdr_priority": 2, "bus": "Dialogue"},
		"music": {"bus": "Music"},
	}
	s.duck_rules = PackedStringArray(["res://examples/mixing/duck_music_under_dialogue.tres"])
	s.loudness_platform = "console"
	s.loudness_target_lufs = -24.0
	s.loudness_tolerance_lu = 2.0
	ResourceSaver.save(s, "res://examples/mixing/mix_settings.tres")


func _fixtures() -> void:
	var out := "res://tests/fixtures/tres/"
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(out))
	var r := WaveGraphDuckRule.new()
	r.trigger_bus = "Voice"
	r.target_buses = PackedStringArray(["Music", "S\"F\\X", "Ünï"])
	r.amount_db = -12.3
	r.threshold_db = -45.0
	r.attack_ms = 1.0 / 3.0
	r.release_ms = 123456.7
	r.hold_ms = 0.0
	ResourceSaver.save(r, out + "duck_values.tres")
	ResourceSaver.save(WaveGraphDuckRule.new(), out + "duck_default.tres")
	ResourceSaver.save(WaveGraphMixSnapshot.new(), out + "snapshot_empty.tres")
	var s := WaveGraphMixSnapshot.new()
	s.set_bus_volume_db("Zeta", -6.0)
	s.set_bus_volume_db("Alpha", 0.1)
	s.set_bus_mute("Alpha", true)
	s.set_effect_parameter("Alpha", 1, "cutoff_hz", 1.0 / 3.0)
	s.set_effect_enabled("Alpha", 0, true)
	var floats := [1e-7, 1e20, -0.0, 1000000.0, 123456789.0, 0.0001, 1e-05, 1e15, 1e14, 98765.4321, 0.00012345679]
	for i in floats.size():
		s.set_effect_parameter("Alpha", 0, "f%02d" % i, floats[i])
	var b: Dictionary = s.buses
	var d := {"text": "line1\nline2\t\"q\" \\ é", "int": 5, "arr": [1, 2.5, "x", true, null], "empty": {}, "earr": [],
		"sn": &"name", "v2": Vector2(1.5, 2), "f64": 0.1 + 0.2, 3: "int key", 1.5: "float key", "B": "B", "_": "_"}
	# Doubles Godot itself reads back exactly (its parser rounds some
	# 17-digit values differently, so a resave would change them).
	for i in [4, 6, 8]:
		d["d%02d" % i] = floats[i] * 1.0000000000001
	b["Str"] = d
	s.buses = b
	s.resource_name = "values"
	ResourceSaver.save(s, out + "snapshot_values.tres")
	var m := WaveGraphMixSettings.new()
	m.categories = {"ui": {"max_voices": 0, "steal": "oldest", "unknown_key": [1, 2]}, "explosions": {"max_voices": 4, "steal": "quietest", "hdr_priority": 3}}
	m.virtual_threshold_db = -54.5
	m.hdr_enabled = true
	m.hdr_window_db = 24.0
	m.hdr_ratio = 0.35
	m.hdr_release_db_per_second = 12.5
	ResourceSaver.save(m, out + "settings_values.tres")
	ResourceSaver.save(WaveGraphMixSettings.new(), out + "settings_default.tres")
