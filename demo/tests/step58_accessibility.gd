# SPDX-License-Identifier: Apache-2.0
extends WGTest
## Accessibility: hearing profiles, mono fold and balance through
## WaveGraphMixer (docs: mixing.md "Accessibility").
## The profiles list; the player's profile fades in and out like a snapshot;
## built-in snapshots (get_accessibility_snapshot) blend a profile by their
## weight and priority; the stage's effect lands on Master only once
## accessibility does something and leaves on reset(); audio through the
## effect: the mono check puts a hard-left sound in the right ear, balance
## silences a side, a high-frequency profile lifts 8 kHz and not 100 Hz,
## dialogue clarity raises dialogue categories and lowers the rest; the meter
## reads correlation; snapshots and mix settings save the new keys and load
## them back.

var mixer: Object
var rate := 48000.0


func _ready() -> void:
	test_name = "STEP58"
	rate = AudioServer.get_mix_rate()
	mixer = WaveGraphMixer.get_singleton()
	mixer.reset()
	mixer.auto_update = false
	_profiles()
	_untouched()
	_player_profile()
	_snapshots()
	_audio()
	_categories()
	_files()
	mixer.reset()
	check("reset takes the effect off Master", not _has_effect())
	mixer.auto_update = true
	finish()


func _has_effect() -> bool:
	var bus := AudioServer.get_bus_index("Master")
	for i in AudioServer.get_bus_effect_count(bus):
		if AudioServer.get_bus_effect(bus, i) is AudioEffectWaveGraphAccessibility:
			return true
	return false


func _steps(n: int, dt := 0.05) -> void:
	for i in n:
		mixer.update(dt)


func _profiles() -> void:
	var list: Array = mixer.get_accessibility_profiles()
	var ids := []
	for p in list:
		ids.append(p.id)
	check("seven profiles", list.size() == 7, str(ids))
	for id in ["off", "mild_hf_loss", "moderate_hf_loss", "low_frequency_loss", "tinnitus", "dialogue_clarity", "night_mode"]:
		check("profile %s is listed" % id, ids.has(id))
	check("profiles carry a name, a description and parameters", list[1].name == "Mild high-frequency loss" and list[1].description != "" and list[1].params.high_shelf_db > 0.0, str(list[1]))


func _untouched() -> void:
	_steps(3)
	check("nothing on Master until accessibility is used", not _has_effect())
	check("params neutral and inactive", not mixer.get_accessibility_params().active)


func _player_profile() -> void:
	mixer.set_accessibility_profile("dialogue_clarity", 500.0)
	mixer.update(0.25)
	var half: Dictionary = mixer.get_accessibility_params()
	check("the profile fades in (half way after 250 of 500 ms)", absf(half.peak1_db - 2.0) < 0.01 and absf(half.dialogue_db - 2.0) < 0.01, str(half.peak1_db))
	check("the effect is on Master", _has_effect())
	mixer.update(0.3)
	var full: Dictionary = mixer.get_accessibility_params()
	check("fully in", is_equal_approx(full.peak1_db, 4.0) and is_equal_approx(full.others_db, -6.0), str(full))
	mixer.accessibility_amount = 0.5
	mixer.update(0.05)
	check("amount scales the profile", is_equal_approx(mixer.get_accessibility_params().peak1_db, 2.0))
	mixer.accessibility_amount = 1.0
	mixer.set_accessibility_profile("night_mode", 200.0)
	mixer.update(0.1)
	var cross: Dictionary = mixer.get_accessibility_params()
	check("switching crossfades the two profiles", cross.comp_ratio > 1.0 and cross.comp_ratio < 4.0 and cross.dialogue_db > 2.0 and cross.dialogue_db < 4.0, "%s %s" % [cross.comp_ratio, cross.dialogue_db])
	_steps(6)
	var night: Dictionary = mixer.get_accessibility_params()
	check("then the new profile alone", is_equal_approx(night.comp_ratio, 4.0) and is_equal_approx(night.dialogue_db, 3.0) and is_zero_approx(night.peak1_db), str(night))
	check("get_accessibility_profile", mixer.get_accessibility_profile() == "night_mode")
	mixer.set_accessibility_profile("off", 0.0)
	mixer.update(0.05)
	check("off: neutral again", is_equal_approx(mixer.get_accessibility_params().comp_ratio, 1.0))


func _snapshots() -> void:
	var s: WaveGraphMixSnapshot = mixer.get_accessibility_snapshot("mild_hf_loss")
	check("built-in snapshot names its profile", s.accessibility_profile == "mild_hf_loss")
	check("the same snapshot object per profile", mixer.get_accessibility_snapshot("Mild high-frequency loss") == s)
	mixer.push_snapshot(s, 400.0)
	mixer.update(0.2)
	check("a pushed accessibility snapshot fades its profile in", absf(mixer.get_accessibility_params().high_shelf_db - 3.0) < 0.01, str(mixer.get_accessibility_params().high_shelf_db))
	var hi: WaveGraphMixSnapshot = mixer.get_accessibility_snapshot("low_frequency_loss")
	mixer.push_snapshot(hi, 0.0, 10)
	mixer.update(0.2)
	var p: Dictionary = mixer.get_accessibility_params()
	check("a higher-priority snapshot wins when fully in", is_equal_approx(p.low_shelf_db, 8.0) and is_zero_approx(p.high_shelf_db), str(p))
	mixer.pop_snapshot(hi, 0.0)
	mixer.pop_snapshot(s, 200.0)
	_steps(6)
	check("popped snapshots leave the profile", is_zero_approx(mixer.get_accessibility_params().high_shelf_db) and mixer.get_active_snapshots().is_empty())
	# An authored snapshot can carry a profile next to its bus levels.
	var dive := WaveGraphMixSnapshot.new()
	dive.accessibility_profile = "tinnitus"
	mixer.push_snapshot(dive, 0.0)
	mixer.update(0.05)
	check("authored snapshots with a profile blend it", mixer.get_accessibility_params().peak2_db < -7.0)
	mixer.pop_snapshot(dive, 0.0)
	mixer.update(0.05)


func _tone(hz: float, l: float, r: float, frames: int) -> PackedVector2Array:
	var out := PackedVector2Array()
	out.resize(frames)
	for i in frames:
		var v := sin(TAU * hz * i / rate)
		out[i] = Vector2(v * l, v * r)
	return out


func _rms(f: PackedVector2Array, ch: int, from: int) -> float:
	var s := 0.0
	for i in range(from, f.size()):
		var v: float = f[i].x if ch == 0 else f[i].y
		s += v * v
	return sqrt(s / (f.size() - from))


func _db(v: float) -> float:
	return 20.0 * log(maxf(v, 1e-12)) / log(10.0)


func _audio() -> void:
	var fx := AudioEffectWaveGraphAccessibility.new()
	var n := int(rate * 0.5)
	var skip := int(rate * 0.1)
	mixer.set_accessibility_profile("off", 0.0)
	mixer.accessibility_mono = true
	mixer.update(0.05)
	var out: PackedVector2Array = fx.process_frames(_tone(440.0, 0.5, 0.0, n))
	var right_db := _db(_rms(out, 1, skip) / (0.5 / sqrt(2.0)))
	check("mono check: a hard-left sound reaches the right ear 3 dB down", absf(right_db + 3.01) < 0.05, "%.3f dB" % right_db)
	mixer.accessibility_mono_law_db = -6.0
	mixer.update(0.05)
	out = fx.process_frames(_tone(440.0, 0.25, 0.25, n))
	check("-6 dB law keeps a centred sound's level", absf(_db(_rms(out, 0, skip) / (0.25 / sqrt(2.0)))) < 0.05)
	mixer.accessibility_mono_law_db = -3.0
	mixer.accessibility_mono = false
	mixer.accessibility_balance = 1.0
	mixer.update(0.05)
	out = fx.process_frames(_tone(440.0, 0.25, 0.25, n))
	check("balance +1 silences the left", _rms(out, 0, skip) < 1e-5 and absf(_db(_rms(out, 1, skip) / (0.25 / sqrt(2.0)))) < 0.05)
	mixer.accessibility_balance = 0.0
	mixer.set_accessibility_profile("mild_hf_loss", 0.0)
	mixer.update(0.05)
	var lo := _db(_rms(fx.process_frames(_tone(100.0, 0.003, 0.003, n)), 0, skip) / (0.003 / sqrt(2.0)))
	var hi := _db(_rms(fx.process_frames(_tone(8000.0, 0.003, 0.003, n)), 0, skip) / (0.003 / sqrt(2.0)))
	check("mild high-frequency loss: 8 kHz up 6+ dB, 100 Hz unchanged", hi > 6.0 and absf(lo) < 0.5, "8k %.2f, 100 Hz %.2f" % [hi, lo])
	mixer.set_accessibility_profile("off", 0.0)
	mixer.update(0.05)
	var m: Dictionary = mixer.get_accessibility_meter()
	for k in ["correlation", "fold_db", "input_db", "input_peak_db", "output_peak_db", "gain_reduction_db", "transition", "active"]:
		check("meter has %s" % k, m.has(k))
	check("the stage is active", m.active)


func _categories() -> void:
	mixer.set_accessibility_dialogue_categories(PackedStringArray(["dialogue", "vo"]))
	check("dialogue categories", mixer.get_accessibility_dialogue_categories() == PackedStringArray(["dialogue", "vo"]))
	mixer.set_accessibility_profile("dialogue_clarity", 0.0)
	mixer.update(0.05)
	var p: Dictionary = mixer.get_accessibility_params()
	check("dialogue clarity: dialogue +4 dB, others -6 dB", is_equal_approx(p.dialogue_db, 4.0) and is_equal_approx(p.others_db, -6.0))
	mixer.set_accessibility_profile("off", 0.0)
	mixer.update(0.05)
	mixer.set_accessibility_dialogue_categories(PackedStringArray())
	check("empty dialogue categories mean \"dialogue\"", mixer.get_accessibility_dialogue_categories() == PackedStringArray(["dialogue"]))


func _files() -> void:
	var s := WaveGraphMixSnapshot.new()
	s.set_bus_volume_db("Music", -6.0)
	s.accessibility_profile = "night_mode"
	var sp := "user://step58_snapshot.tres"
	ResourceSaver.save(s, sp)
	var text := FileAccess.get_file_as_string(sp)
	check("a snapshot saves accessibility_profile after its buses", text.find("accessibility_profile = \"night_mode\"") > text.find("buses = "), text)
	var back: WaveGraphMixSnapshot = ResourceLoader.load(sp, "", ResourceLoader.CACHE_MODE_IGNORE)
	check("and loads it back", back.accessibility_profile == "night_mode")

	var st := WaveGraphMixSettings.new()
	st.accessibility_profile = "dialogue_clarity"
	st.accessibility_amount = 0.75
	st.accessibility_mono = true
	st.accessibility_mono_law_db = -6.0
	st.accessibility_balance = -0.5
	st.accessibility_dialogue_categories = PackedStringArray(["dialogue", "vo"])
	var path := "user://step58_settings.tres"
	ResourceSaver.save(st, path)
	var t := FileAccess.get_file_as_string(path)
	var keys := ["accessibility_profile", "accessibility_amount", "accessibility_mono", "accessibility_mono_law_db", "accessibility_balance", "accessibility_dialogue_categories"]
	var last := -1
	var ordered := true
	for k in keys:
		var at := t.find(k + " = ")
		ordered = ordered and at > last
		last = at
	check("settings save the accessibility keys in order", ordered, t)
	var st2: WaveGraphMixSettings = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE)
	check("settings load them back", st2.accessibility_profile == "dialogue_clarity" and is_equal_approx(st2.accessibility_amount, 0.75) and st2.accessibility_mono and is_equal_approx(st2.accessibility_mono_law_db, -6.0) and is_equal_approx(st2.accessibility_balance, -0.5) and st2.accessibility_dialogue_categories == PackedStringArray(["dialogue", "vo"]))
	var defaults := WaveGraphMixSettings.new()
	ResourceSaver.save(defaults, "user://step58_defaults.tres")
	check("defaults are left out of the file", FileAccess.get_file_as_string("user://step58_defaults.tres").find("accessibility") < 0)
	mixer.apply_settings(st2)
	mixer.update(0.05)
	var p: Dictionary = mixer.get_accessibility_params()
	check("apply_settings applies the profile, amount, mono, law and balance", mixer.get_accessibility_profile() == "dialogue_clarity" and is_equal_approx(p.peak1_db, 3.0) and is_equal_approx(p.mono, 1.0) and is_equal_approx(p.mono_law_db, -6.0) and is_equal_approx(p.balance, -0.5), str(p))
	check("and the dialogue categories", mixer.get_accessibility_dialogue_categories() == PackedStringArray(["dialogue", "vo"]))
