extends WGTest
## Step 29: game mixing. Loudness measurement (BS.1770) and normalize, mix
## snapshots (blend after fades, priority order), duck rules (attack and
## release timing), voice categories with limits and every steal policy (no
## click at a steal), virtual voices resuming at the right timeline position,
## HDR, mix settings files (applied, and saved by Godot exactly as WaveGraph
## Studio writes them), and zero allocations in the mix path (audit builds).

const MONO_M20 := "res://tests/fixtures/loud_1k_mono_m20.wav"
const STEREO_M23 := "res://tests/fixtures/loud_1k_stereo_m23.wav"
const MONO_M30 := "res://tests/fixtures/loud_1k_mono_m30.wav"
const GATED_M20 := "res://tests/fixtures/loud_1k_gated_m20.wav"
const SINE_440 := "res://tests/fixtures/sine_mono_48k.wav" # 440 Hz, amplitude 0.5, 2 s
const LONG_300 := "res://tests/fixtures/tone_gravel_300hz.wav" # 300 Hz, 3 s

var mixer: WaveGraphMixer
var rate := 48000.0


func _ready() -> void:
	test_name = "STEP29"
	rate = AudioServer.get_mix_rate()
	mixer = WaveGraphMixer.get_singleton()
	check("the mixer is also an Engine singleton", Engine.get_singleton("WaveGraphMixer") == mixer)
	mixer.reset()
	mixer.auto_update = false
	_loudness()
	_normalize()
	_snapshots()
	_ducking()
	_categories()
	_virtual_voices()
	_hdr()
	mixer.reset()
	_settings_files()
	mixer.reset()
	_bus_edge_cases()
	_voice_slots()
	await _live_recording_ring()
	mixer.reset()
	await _allocations()
	mixer.reset()
	finish()


## On Play -> Random Clip (one clip) -> Play Clip -> Output.
static func clip_graph(path: String, category := "", priority := 0, normalize_on := "", target := -16.0) -> WaveGraph:
	var g := WaveGraph.new()
	var on_play := g.add_node("on_play", Vector2.ZERO)
	var pick := g.add_node("random_clip", Vector2(200, 0))
	var play := g.add_node("play_clip", Vector2(400, 0))
	var out := g.add_node("output", Vector2(600, 0))
	g.set_node_property(pick, "sets", [{"clips": [path]}])
	if normalize_on == "random_clip":
		g.set_node_property(pick, "normalize", true)
		g.set_node_property(pick, "normalize_lufs", target)
	elif normalize_on == "play_clip":
		g.set_node_property(play, "normalize", true)
		g.set_node_property(play, "normalize_lufs", target)
	g.connect_pins(on_play, "fire", pick, "pick")
	g.connect_pins(pick, "clip", play, "clip")
	g.connect_pins(pick, "picked", play, "play")
	g.connect_pins(play, "audio", out, "audio")
	g.category = category
	g.priority = priority
	g.random_seed = 7
	return g


static func mix(pb: AudioStreamPlayback, frames: int) -> PackedVector2Array:
	var out := PackedVector2Array()
	while out.size() < frames:
		var chunk := pb.mix_audio(1.0, mini(512, frames - out.size()))
		out.append_array(chunk)
		if chunk.size() == 0 or not pb.is_playing():
			break
	return out


static func max_step(frames: PackedVector2Array, from := 1) -> float:
	var m := 0.0
	for i in range(maxi(1, from), frames.size()):
		m = maxf(m, absf(frames[i].x - frames[i - 1].x))
	return m


func _bus(bus_name: String) -> int:
	var idx := AudioServer.get_bus_index(bus_name)
	if idx < 0:
		AudioServer.add_bus()
		idx = AudioServer.bus_count - 1
		AudioServer.set_bus_name(idx, bus_name)
	return idx


func _loudness() -> void:
	var m20: Dictionary = WaveGraph.measure_loudness(MONO_M20)
	var s23: Dictionary = WaveGraph.measure_loudness(STEREO_M23)
	var m30: Dictionary = WaveGraph.measure_loudness(MONO_M30)
	var gated: Dictionary = WaveGraph.measure_loudness(GATED_M20)
	check("mono 1 kHz at -20 dBFS measures -23.0 LUFS", absf(m20.lufs + 23.0) < 0.5, "%.2f LUFS" % m20.lufs)
	check("a mono clip is measured as one channel", m20.channels == 1, str(m20.channels))
	check("stereo 1 kHz at -23 dBFS measures -23.0 LUFS (EBU 3341 case 1)", absf(s23.lufs + 23.0) < 0.5, "%.2f LUFS" % s23.lufs)
	check("mono 1 kHz at -30 dBFS measures -33.0 LUFS", absf(m30.lufs + 33.0) < 0.5, "%.2f LUFS" % m30.lufs)
	check("the absolute gate ignores silence", absf(gated.lufs + 23.0) < 0.5, "%.2f LUFS" % gated.lufs)
	check("sample peak is reported in dBFS", absf(m20.peak_db + 20.0) < 0.3, "%.2f dB" % m20.peak_db)


func _normalize() -> void:
	var lufs: float = WaveGraph.measure_loudness(MONO_M20).lufs
	var plain := peak(clip_graph(MONO_M20).render_voice({}, 9600))
	var by_pick := peak(clip_graph(MONO_M20, "", 0, "random_clip", -16.0).render_voice({}, 9600))
	var by_play := peak(clip_graph(MONO_M20, "", 0, "play_clip", -30.0).render_voice({}, 9600))
	var want_pick := db_to_linear(-16.0 - lufs)
	var want_play := db_to_linear(-30.0 - lufs)
	check("normalize is off by default (unity gain)", absf(plain - 0.1) < 0.003, "peak %.4f" % plain)
	check("Random Clip normalize applies a static gain to -16 LUFS", absf(by_pick / plain - want_pick) < 0.01 * want_pick, "x%.4f, want x%.4f" % [by_pick / plain, want_pick])
	check("Play Clip normalize applies its own target (-30 LUFS)", absf(by_play / plain - want_play) < 0.01 * want_play, "x%.4f, want x%.4f" % [by_play / plain, want_play])
	var defaults: Dictionary = {}
	for t: Dictionary in WaveGraph.get_node_catalog():
		defaults[t.id] = t.properties
	var all_off := true
	for id in ["play_clip", "random_clip", "loop_clip", "clip_sequence"]:
		all_off = all_off and defaults[id].get("normalize", null) == false and is_equal_approx(defaults[id].get("normalize_lufs", 0.0), -16.0)
	check("the four clip nodes offer normalize (off, -16 LUFS)", all_off)

	# Clip settings make a prepared variant; normalize measures that variant
	# (here 12 dB louder), so the normalized level doesn't change.
	var boosted := clip_graph(MONO_M20, "", 0, "random_clip", -16.0)
	boosted.set_node_property(2, "clip_settings", {MONO_M20: {"gain_db": 12.0}})
	var by_variant := peak(boosted.render_voice({}, 9600))
	check("normalize measures the clip-settings variant that plays", absf(by_variant - by_pick) < 0.01 * by_pick, "%.4f vs %.4f" % [by_variant, by_pick])
	var louder := clip_graph(MONO_M20)
	louder.set_node_property(2, "clip_settings", {MONO_M20: {"gain_db": 12.0}})
	check("without normalize the variant's own gain is heard", absf(peak(louder.render_voice({}, 9600)) / plain - db_to_linear(12.0)) < 0.05)


func _snapshots() -> void:
	var music := _bus("WGMusic")
	var sfx := _bus("WGSfx")
	AudioServer.set_bus_volume_db(music, 0.0)
	AudioServer.set_bus_volume_db(sfx, 0.0)
	var lp := AudioEffectLowPassFilter.new()
	lp.cutoff_hz = 2000.0
	AudioServer.add_bus_effect(music, lp)

	var under := WaveGraphMixSnapshot.new()
	under.set_bus_volume_db("WGMusic", -12.0)
	under.set_effect_parameter("WGMusic", 0, "cutoff_hz", 500.0)
	mixer.push_snapshot(under, 100.0, 0)
	mixer.update(0.05)
	check("half way through a fade the weight is 0.5", is_equal_approx(mixer.get_snapshot_weight(under), 0.5), str(mixer.get_snapshot_weight(under)))
	check("bus volume blends in dB", absf(AudioServer.get_bus_volume_db(music) + 6.0) < 0.01, "%.3f dB" % AudioServer.get_bus_volume_db(music))
	check("a cutoff blends in log frequency", absf(lp.cutoff_hz - 1000.0) < 1.0, "%.1f Hz" % lp.cutoff_hz)
	mixer.update(0.05)
	check("after the fade the snapshot holds fully", absf(AudioServer.get_bus_volume_db(music) + 12.0) < 0.01 and absf(lp.cutoff_hz - 500.0) < 0.5, "%.2f dB, %.1f Hz" % [AudioServer.get_bus_volume_db(music), lp.cutoff_hz])

	var pause := WaveGraphMixSnapshot.new()
	pause.set_bus_volume_db("WGMusic", -30.0)
	var low := WaveGraphMixSnapshot.new()
	low.set_bus_volume_db("WGMusic", 0.0)
	mixer.push_snapshot(pause, 0.0, 10)
	mixer.push_snapshot(low, 0.0, 5) # pushed later but lower priority
	mixer.update(0.0)
	var order: Array = mixer.get_active_snapshots()
	check("active snapshots are ordered by priority", order == [under, low, pause])
	check("the highest priority snapshot wins", absf(AudioServer.get_bus_volume_db(music) + 30.0) < 0.01, "%.2f dB" % AudioServer.get_bus_volume_db(music))
	mixer.pop_snapshot(pause, 0.0)
	mixer.update(0.0)
	check("popping it reveals the next one", absf(AudioServer.get_bus_volume_db(music)) < 0.01 and not mixer.is_snapshot_active(pause), "%.2f dB" % AudioServer.get_bus_volume_db(music))
	mixer.set_snapshot_weight(low, 0.5, 0.0)
	mixer.update(0.0)
	check("a blend weight mixes a snapshot with the layers below", absf(AudioServer.get_bus_volume_db(music) + 6.0) < 0.01, "%.2f dB" % AudioServer.get_bus_volume_db(music))

	var muted := WaveGraphMixSnapshot.new()
	muted.set_bus_mute("WGSfx", true)
	muted.set_effect_enabled("WGMusic", 0, false)
	mixer.push_snapshot(muted, 200.0, 0)
	mixer.update(0.1)
	check("mute fades the volume first", not AudioServer.is_bus_mute(sfx) and absf(AudioServer.get_bus_volume_db(sfx) + 40.0) < 0.01, "%.2f dB" % AudioServer.get_bus_volume_db(sfx))
	check("an effect switches off half way", not AudioServer.is_bus_effect_enabled(music, 0))
	mixer.update(0.1)
	check("then mutes the bus", AudioServer.is_bus_mute(sfx))

	mixer.clear_snapshots(0.0)
	mixer.update(0.0)
	check("clearing snapshots restores the buses", absf(AudioServer.get_bus_volume_db(music)) < 0.01 and not AudioServer.is_bus_mute(sfx) and AudioServer.is_bus_effect_enabled(music, 0) and absf(lp.cutoff_hz - 2000.0) < 0.5,
		"%.2f dB, %.1f Hz" % [AudioServer.get_bus_volume_db(music), lp.cutoff_hz])
	# A level the game sets while the mixer controls the bus becomes the new base.
	mixer.push_snapshot(under, 0.0, 0)
	mixer.update(0.0)
	AudioServer.set_bus_volume_db(music, -3.0)
	mixer.pop_snapshot(under, 0.0)
	mixer.update(0.0)
	check("a game-set bus volume becomes the base", absf(AudioServer.get_bus_volume_db(music) + 3.0) < 0.01, "%.2f dB" % AudioServer.get_bus_volume_db(music))
	mixer.reset()
	AudioServer.set_bus_volume_db(music, 0.0)


func _ducking() -> void:
	var music := _bus("WGMusic")
	AudioServer.set_bus_volume_db(music, 0.0)
	var rule := WaveGraphDuckRule.new()
	rule.trigger_category = "dialogue"
	rule.target_buses = PackedStringArray(["WGMusic"])
	rule.amount_db = -12.0
	rule.threshold_db = -40.0
	rule.attack_ms = 100.0
	rule.release_ms = 200.0
	rule.hold_ms = 0.0
	mixer.add_duck_rule(rule)
	mixer.update(0.05)
	check("no dialogue, no ducking", absf(mixer.get_duck_db(rule)) < 0.001)

	var line := clip_graph(SINE_440, "dialogue")
	var pb := line.instantiate_playback()
	pb.start(0.0)
	mix(pb, 1024)
	mixer.update(0.05)
	check("attack: half the amount after half the attack time", absf(mixer.get_duck_db(rule) + 6.0) < 0.01, "%.2f dB" % mixer.get_duck_db(rule))
	check("the target bus follows", absf(AudioServer.get_bus_volume_db(music) + 6.0) < 0.01, "%.2f dB" % AudioServer.get_bus_volume_db(music))
	mixer.update(0.05)
	mixer.update(0.05)
	check("fully ducked after the attack time", absf(mixer.get_duck_db(rule) + 12.0) < 0.01, "%.2f dB" % mixer.get_duck_db(rule))
	pb.stop()
	mixer.update(0.1)
	check("release: half way back after half the release time", absf(mixer.get_duck_db(rule) + 6.0) < 0.01, "%.2f dB" % mixer.get_duck_db(rule))
	mixer.update(0.1)
	check("back to the base level after the release time", absf(AudioServer.get_bus_volume_db(music)) < 0.01, "%.2f dB" % AudioServer.get_bus_volume_db(music))
	rule.hold_ms = 150.0
	pb.start(0.0)
	mix(pb, 512)
	mixer.update(0.1)
	pb.stop()
	mixer.update(0.1)
	check("hold keeps the duck after the trigger stops", mixer.get_duck_db(rule) < -11.99, "%.2f dB" % mixer.get_duck_db(rule))
	mixer.remove_duck_rule(rule)
	mixer.reset()
	AudioServer.set_bus_volume_db(music, 0.0)


func _categories() -> void:
	mixer.set_category("wg_oldest", {"max_voices": 2, "steal": "oldest"})
	check("category settings read back", mixer.get_category("wg_oldest") == {"max_voices": 2, "steal": "oldest", "hdr_priority": 0}, str(mixer.get_category("wg_oldest")))
	var g := clip_graph(SINE_440, "wg_oldest")
	var a := g.instantiate_playback()
	var b := g.instantiate_playback()
	var c := g.instantiate_playback()
	a.start(0.0)
	mix(a, 1024)
	b.start(0.0)
	var normal := mix(b, 1024)
	check("two voices in the category", mixer.get_category_voice_count("wg_oldest") == 2)
	var steals_before: int = mixer.get_stats().steals
	c.start(0.0)
	check("a third voice steals one: still two", mixer.get_category_voice_count("wg_oldest") == 2 and mixer.get_stats().steals == steals_before + 1)
	var tail := mix(a, 2048)
	var fade_frames := int(rate * 0.008)
	check("the stolen (oldest) voice fades out in about 8 ms and ends", not a.is_playing() and tail.size() <= fade_frames + 2 and tail.size() >= fade_frames - 2, "%d frames" % tail.size())
	check("the fade adds no click (max sample step)", max_step(tail) <= max_step(normal) * 1.05 + 1e-4, "%.4f vs %.4f" % [max_step(tail), max_step(normal)])
	check("the last frame of the fade is silent", tail.size() > 0 and absf(tail[tail.size() - 1].x) < 1e-6)
	check("the other voices keep playing", b.is_playing() and c.is_playing() and mix(c, 512).size() == 512)
	for p in [a, b, c]:
		p.stop()
	check("stopping frees the slots", mixer.get_category_voice_count("wg_oldest") == 0)

	mixer.set_category("wg_refuse", {"max_voices": 1, "steal": "refuse_new"})
	var r := clip_graph(SINE_440, "wg_refuse")
	var r1 := r.instantiate_playback()
	var r2 := r.instantiate_playback()
	r1.start(0.0)
	r2.start(0.0)
	check("refuse_new keeps the playing voice", r1.is_playing() and not r2.is_playing() and r2.was_refused())
	r1.stop()

	mixer.set_category("wg_prio", {"max_voices": 1, "steal": "lowest_priority"})
	var mid := clip_graph(SINE_440, "wg_prio", 5).instantiate_playback()
	var lower := clip_graph(SINE_440, "wg_prio", 1).instantiate_playback()
	var higher := clip_graph(SINE_440, "wg_prio", 9).instantiate_playback()
	mid.start(0.0)
	lower.start(0.0)
	check("lowest_priority refuses a voice that matters less", mid.is_playing() and lower.was_refused())
	higher.start(0.0)
	mix(mid, 1024)
	check("and steals for one that matters more", not mid.is_playing() and higher.is_playing() and higher.get_priority() == 9)
	higher.stop()

	mixer.set_category("wg_quiet", {"max_voices": 2, "steal": "quietest"})
	var qg := clip_graph(SINE_440, "wg_quiet")
	var loud := qg.instantiate_playback()
	var quiet := qg.instantiate_playback()
	loud.start(0.0)
	quiet.start(0.0)
	quiet.set_audibility(0.1)
	mix(quiet, 512)
	mix(loud, 512)
	var q3 := qg.instantiate_playback()
	q3.start(0.0)
	mix(quiet, 1024)
	mix(loud, 512)
	check("quietest steals the voice heard least", not quiet.is_playing() and loud.is_playing())
	for p in [loud, q3]:
		p.stop()

	mixer.set_category("wg_far", {"max_voices": 2, "steal": "farthest"})
	var fg := clip_graph(SINE_440, "wg_far")
	var near := fg.instantiate_playback()
	var far := fg.instantiate_playback()
	near.start(0.0)
	far.start(0.0)
	near.set_listener_distance(2.0)
	far.set_listener_distance(40.0)
	var f3 := fg.instantiate_playback()
	f3.start(0.0)
	mix(far, 1024)
	check("farthest steals the most distant voice", not far.is_playing() and near.is_playing())
	for p in [near, f3]:
		p.stop()

	var plain := clip_graph(SINE_440)
	check("graphs without a category save no mixing keys", not plain.to_text().contains("\"category\"") and not plain.to_text().contains("\"priority\""))
	var keyed := clip_graph(SINE_440, "wg_oldest", 3)
	keyed.virtualize = true
	var reloaded := WaveGraph.new()
	reloaded.from_text(keyed.to_text())
	check("category, priority and virtualize round-trip", reloaded.category == "wg_oldest" and reloaded.priority == 3 and reloaded.virtualize)


func _virtual_voices() -> void:
	var g := clip_graph(LONG_300)
	g.virtualize = true
	var ref := clip_graph(LONG_300).instantiate_playback()
	ref.start(0.0)
	var reference := mix(ref, 512 * 100)
	ref.stop()

	var pb := g.instantiate_playback()
	pb.start(0.0)
	var out := mix(pb, 512 * 20)
	pb.set_audibility(0.0) # below the -60 dB threshold
	var silent := mix(pb, 512 * 40)
	check("an inaudible voice goes virtual", pb.is_virtual() and mixer.get_virtual_voice_count() >= 1)
	check("a virtual voice renders silence", peak(silent) == 0.0 and silent.size() == 512 * 40)
	pb.set_audibility(1.0)
	out.append_array(silent)
	out.append_array(mix(pb, 512 * 40))
	check("it becomes real again when audible", not pb.is_virtual())
	var resume := 512 * 60
	var fade := int(rate * 0.005)
	var worst := 0.0
	for i in range(resume + fade, out.size()):
		worst = maxf(worst, (out[i] - reference[i]).length())
	check("it resumes at the same timeline position as a voice that never stopped", worst < 1e-5, "max difference %.8f" % worst)
	check("resuming fades in without a click", max_step(out.slice(resume - 1, resume + fade + 1)) <= max_step(reference.slice(0, 4096)) * 1.05 + 1e-4)
	pb.stop()

	var never := clip_graph(LONG_300).instantiate_playback()
	never.start(0.0)
	never.set_audibility(0.0)
	var heard := mix(never, 2048)
	check("without virtualize an inaudible voice still renders", peak(heard) > 0.1 and not never.is_virtual())
	never.stop()

	# Play Clip loop mode (intro -> loop region) keeps its place while virtual too.
	var looped := clip_graph(LONG_300)
	looped.set_node_property(3, "mode", "loop")
	looped.set_node_property(3, "clip_settings", {LONG_300: {"loop_start": 0.5, "loop_end": 1.5}})
	var loop_ref_pb := looped.instantiate_playback()
	loop_ref_pb.start(0.0)
	var loop_ref := mix(loop_ref_pb, 512 * 400) # about 4 s: several passes through the loop
	loop_ref_pb.stop()
	var vlooped := WaveGraph.new()
	vlooped.from_text(looped.to_text())
	vlooped.virtualize = true
	var lpb := vlooped.instantiate_playback()
	lpb.start(0.0)
	var lout := mix(lpb, 512 * 50)
	lpb.set_audibility(0.0)
	lout.append_array(mix(lpb, 512 * 150))
	lpb.set_audibility(1.0)
	lout.append_array(mix(lpb, 512 * 200))
	var lworst := 0.0
	for i in range(512 * 200 + fade, mini(lout.size(), loop_ref.size())):
		lworst = maxf(lworst, (lout[i] - loop_ref[i]).length())
	check("a looping Play Clip resumes in step after passing the loop seam while virtual", lout.size() == loop_ref.size() and lworst < 1e-5, "max difference %.8f, %d/%d frames" % [lworst, lout.size(), loop_ref.size()])
	lpb.stop()


func _hdr() -> void:
	mixer.set_category("wg_explosion", {"hdr_priority": 0})
	mixer.set_category("wg_ambient", {"hdr_priority": 0})
	mixer.hdr_enabled = true
	mixer.hdr_window_db = 30.0
	mixer.hdr_ratio = 0.5
	var boom := clip_graph(SINE_440, "wg_explosion").instantiate_playback() # peak -6 dBFS
	var amb := clip_graph(MONO_M30, "wg_ambient").instantiate_playback() # peak -30 dBFS
	boom.start(0.0)
	amb.start(0.0)
	mix(boom, 512)
	mix(amb, 512)
	for i in 5:
		mixer.update(0.05)
	var top := mixer.get_hdr_top_db()
	check("the loudest category sets the top of the window", absf(top + 6.0) < 0.3, "%.2f dB" % top)
	check("the loudest category plays at full level", absf(mixer.get_category_gain_db("wg_explosion")) < 0.01)
	var want := -(top + 30.0) * 0.5
	check("a quieter category is pushed down", absf(mixer.get_category_gain_db("wg_ambient") - want) < 0.3, "%.2f dB, want %.2f" % [mixer.get_category_gain_db("wg_ambient"), want])
	mix(amb, 512) # the gain ramps in across one callback
	var quiet_out := mix(amb, 512)
	check("voices apply their category gain", absf(peak(quiet_out) - 0.0316 * db_to_linear(want)) < 0.002, "peak %.4f" % peak(quiet_out))
	mixer.hdr_window_db = 20.0
	for i in 20:
		mixer.update(0.05)
	check("below the window a category is culled", mixer.get_category_gain_db("wg_ambient") <= -79.9, "%.1f dB" % mixer.get_category_gain_db("wg_ambient"))
	mixer.hdr_enabled = false
	check("turning HDR off restores every category", mixer.get_category_gain_db("wg_ambient") == 0.0)
	boom.stop()
	amb.stop()


## 2.0.1 audit fixes: snapshots only write what they control, mute: false can
## unmute, and a bus renamed under control gets its own levels back.
func _bus_edge_cases() -> void:
	var quiet := _bus("WGQuiet")
	AudioServer.set_bus_volume_db(quiet, -100.0)
	AudioServer.set_bus_mute(quiet, false)
	var mute_only := WaveGraphMixSnapshot.new()
	mute_only.set_bus_mute("WGQuiet", true)
	mixer.push_snapshot(mute_only, 0.0, 0)
	mixer.update(0.0)
	check("a mute-only snapshot leaves a bus set below -80 dB at its level", absf(AudioServer.get_bus_volume_db(quiet) + 100.0) < 0.01 and AudioServer.is_bus_mute(quiet), "%.2f dB" % AudioServer.get_bus_volume_db(quiet))
	mixer.pop_snapshot(mute_only, 0.0)
	mixer.update(0.0)
	check("popping it restores the bus", absf(AudioServer.get_bus_volume_db(quiet) + 100.0) < 0.01 and not AudioServer.is_bus_mute(quiet), "%.2f dB" % AudioServer.get_bus_volume_db(quiet))

	AudioServer.set_bus_volume_db(quiet, 0.0)
	AudioServer.set_bus_mute(quiet, true) # the game mutes it
	var unmute := WaveGraphMixSnapshot.new()
	unmute.set_bus_mute("WGQuiet", false)
	mixer.push_snapshot(unmute, 0.0, 0)
	mixer.update(0.0)
	check("mute: false unmutes a bus the game muted", not AudioServer.is_bus_mute(quiet) and absf(AudioServer.get_bus_volume_db(quiet)) < 0.01, "%.2f dB" % AudioServer.get_bus_volume_db(quiet))
	mixer.pop_snapshot(unmute, 0.0)
	mixer.update(0.0)
	check("popping it mutes the bus again", AudioServer.is_bus_mute(quiet))
	mixer.reset()
	AudioServer.set_bus_mute(quiet, false)

	var ren := _bus("WGRename")
	AudioServer.set_bus_volume_db(ren, 0.0)
	var snap := WaveGraphMixSnapshot.new()
	snap.set_bus_volume_db("WGRename", -20.0)
	mixer.push_snapshot(snap, 0.0, 0)
	mixer.update(0.0)
	check("the snapshot controls the bus", absf(AudioServer.get_bus_volume_db(ren) + 20.0) < 0.01)
	AudioServer.set_bus_name(ren, "WGRenamed")
	mixer.update(0.0)
	mixer.update(0.0)
	check("a bus renamed under control gets its own level back", absf(AudioServer.get_bus_volume_db(ren)) < 0.01, "%.2f dB" % AudioServer.get_bus_volume_db(ren))
	mixer.reset()
	AudioServer.set_bus_name(ren, "WGRename")


## 2.0.1: a voice's registry handle carries a generation, so a write through a
## stale handle can't reach the voice that reuses the slot.
func _voice_slots() -> void:
	mixer.set_category("wg_slot", {})
	var g := clip_graph(SINE_440, "wg_slot")
	var a := g.instantiate_playback() as WaveGraphPlayback
	a.start(0.0)
	mix(a, 512)
	a.stop()
	var b := g.instantiate_playback() as WaveGraphPlayback
	b.start(0.0)
	b.set_audibility(1.0)
	a.set_audibility(0.0) # late write from a stopped voice
	mix(b, 512)
	var level: float = mixer.get_stats().categories["wg_slot"].level_db
	check("a stopped voice's late write doesn't reach the voice reusing its slot", level > -20.0, "%.1f dB" % level)
	b.stop()


## 2.0.1: the live recording ring counts what it overwrote.
func _live_recording_ring() -> void:
	var path := "user://step29_laser.wavegraph"
	ResourceSaver.save(WGTest.template("laser"), path)
	var laser: WaveGraph = load(path)
	var player := AudioStreamPlayer.new()
	add_child(player)
	player.stream = laser
	check("live recording is available in a debug build", WaveGraph.live_record_start(16) == OK)
	player.play()
	await get_tree().process_frame
	for i in 40:
		player.set("parameters/charge", 0.01 * (i + 1))
	var rec := WaveGraph.live_record_stop()
	player.stop()
	check("the ring keeps 16 events and counts the dropped ones", (rec.events as Array).size() == 16 and int(rec.dropped) >= 25, "%d kept, %d dropped" % [(rec.events as Array).size(), int(rec.dropped)])
	player.queue_free()
	DirAccess.remove_absolute(ProjectSettings.globalize_path(path))


func _allocations() -> void:
	# Players in the scene with every mixing feature active: categories with a
	# limit (steals while playing), virtual voices, a duck rule, a snapshot, HDR.
	mixer.auto_update = true
	mixer.set_category("wg_stress", {"max_voices": 3, "steal": "oldest"})
	mixer.set_category("wg_voice", {})
	mixer.hdr_enabled = true
	var rule := WaveGraphDuckRule.new()
	rule.trigger_category = "wg_voice"
	rule.target_buses = PackedStringArray(["WGMusic"])
	mixer.add_duck_rule(rule)
	var snap := WaveGraphMixSnapshot.new()
	snap.set_bus_volume_db("WGMusic", -6.0)
	mixer.push_snapshot(snap, 300.0, 0)
	var g := clip_graph(SINE_440, "wg_stress")
	g.virtualize = true
	var players: Array[AudioStreamPlayer] = []
	for i in 4:
		var p := AudioStreamPlayer.new()
		p.stream = g if i < 3 else clip_graph(SINE_440, "wg_voice")
		p.max_polyphony = 4
		p.volume_db = -90.0 if i == 1 else -24.0 # player 1 is inaudible: virtual
		add_child(p)
		mixer.track_player(p)
		players.append(p)
	# Warm up (first plays compile the graphs on the main thread).
	for p in players:
		p.play()
	await wait_seconds(0.2)
	WaveGraph.reset_mix_stats()
	var steals_before: int = mixer.get_stats().steals
	var end := Time.get_ticks_msec() + 1500
	var n := 0
	var saw_virtual := false
	while Time.get_ticks_msec() < end:
		await get_tree().process_frame
		n += 1
		if n % 6 == 0:
			for p in players:
				p.play()
		saw_virtual = saw_virtual or mixer.get_virtual_voice_count() > 0
	var stats := WaveGraph.get_mix_stats()
	check("the mix path ran", stats.calls > 0, "%d callbacks" % stats.calls)
	check("voices were stolen while playing", mixer.get_stats().steals > steals_before)
	check("the category limit held", mixer.get_category_voice_count("wg_stress") <= 3)
	check("a tracked inaudible player's voice went virtual", saw_virtual)
	if stats.audit:
		check("zero allocations inside the callback", stats.allocations == 0, str(stats.allocations))
	else:
		print("STEP29 note: not an audit build; allocation count not checked")
	for p in players:
		p.stop()
		mixer.untrack_player(p)
	mixer.auto_update = false


## The mix files Studio reads and writes (wgtool tres-roundtrip checks its
## writer against these): Godot must save each one back to the same bytes,
## and the mixer must apply the settings.
func _settings_files() -> void:
	var files := ["res://default_bus_layout.tres", "res://examples/mixing/mix_settings.tres",
		"res://examples/mixing/underwater.tres", "res://examples/mixing/pause_menu.tres",
		"res://examples/mixing/duck_music_under_dialogue.tres"]
	for f in DirAccess.get_files_at("res://tests/fixtures/tres"):
		if f.ends_with(".tres"):
			files.append("res://tests/fixtures/tres/" + f)
	var same := 0
	for path in files:
		var res: Resource = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE)
		var tmp := "user://step29_resave.tres"
		ResourceSaver.save(res, tmp)
		var before := FileAccess.get_file_as_string(path)
		var after := FileAccess.get_file_as_string(tmp)
		if before == after:
			same += 1
		else:
			check("Godot saves %s back unchanged" % path, false, after.substr(0, 200))
	check("Godot saves every mix file back byte for byte", same == files.size(), "%d / %d" % [same, files.size()])

	var settings: WaveGraphMixSettings = load("res://examples/mixing/mix_settings.tres")
	mixer.apply_settings(settings)
	var dialogue := mixer.get_category("dialogue")
	check("apply_settings sets the category limits", dialogue.get("max_voices") == 1 and dialogue.get("steal") == "refuse_new" and dialogue.get("hdr_priority") == 2, str(dialogue))
	check("apply_settings adds the settings' duck rules", int(mixer.get_stats().duck_rules) == 1, str(mixer.get_stats().duck_rules))
	mixer.apply_settings(settings)
	check("applying again replaces them", int(mixer.get_stats().duck_rules) == 1)
	var values: WaveGraphMixSettings = load("res://tests/fixtures/tres/settings_values.tres")
	mixer.apply_settings(values)
	check("apply_settings sets the virtual threshold and HDR", absf(mixer.virtual_threshold_db + 54.5) < 0.01 and mixer.hdr_enabled and absf(mixer.hdr_window_db - 24.0) < 0.001 and absf(mixer.hdr_ratio - 0.35) < 0.001,
		"%.2f dB" % mixer.virtual_threshold_db)
	check("rules from the previous settings are removed", int(mixer.get_stats().duck_rules) == 0)
	check("an unknown category key is ignored", mixer.get_category("ui").get("max_voices") == 0)
	check("the project setting names the settings file", ProjectSettings.get_setting("wavegraph/mixing/settings") == "res://wavegraph_mix.tres")
	check("no settings file: nothing applied", not mixer.apply_project_settings())
