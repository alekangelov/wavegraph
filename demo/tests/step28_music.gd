extends WGTest
## Interactive music (WaveGraphMusic): the music clock lands beats on exact
## frames, transitions wait for their sync point, stems stay sample-aligned,
## layers follow parameters smoothly, stingers wait for the beat, random
## playlists never repeat and are deterministic with a seed, .wavemusic text
## round-trips, Music Clock and Quantize nodes put graph sounds on the grid,
## and the mix callback never allocates (audit builds).

const LEVEL_A := "res://tests/fixtures/music/level_a.wav" # 4 s of 0.25
const LEVEL_B := "res://tests/fixtures/music/level_b.wav" # 4 s of 0.5
const TONE := "res://tests/fixtures/music/tone.wav"
const TONE_INV := "res://tests/fixtures/music/tone_inverted.wav"
const HIT := "res://tests/fixtures/music/hit.wav" # 0.25 s of 0.2
## The text _example_music() saves, committed. The portable build (wgtool
## music-roundtrip, Studio) must read and write these exact bytes too.
const EXAMPLE_TEXT := "res://tests/fixtures/music/example.wavemusic"

var rate := 44100.0
var spb := 22050 # frames per beat at 120 BPM
## Godot's WAV playback (used to decode clips) starts every clip after the same
## short resampler ramp; measured once so audio checks compare like with like.
var latency := 0


func _ready() -> void:
	test_name = "STEP28"
	rate = AudioServer.get_mix_rate()
	spb = int(rate / 2.0)
	var ref := WaveGraphMusic.new()
	ref.add_segment("b", 2)
	ref.add_stem("b", "main", LEVEL_B)
	ref.add_state("s")
	ref.add_to_playlist("s", "b")
	latency = _first_above(ref.render_music(64), 0, 0.25)
	check("clip decoding latency is a couple of frames at most", latency >= 0 and latency <= 4, str(latency))
	_clock()
	_tempo_map()
	_transitions()
	_aligned_stems()
	_layering()
	_stinger()
	_random_playlist()
	_round_trip()
	_editing_api()
	_example()
	_graph_nodes()
	_limit_sync_bars()
	_limit_tempo()
	_limit_segment_size()
	_limit_volume()
	_restart_finished()
	await _live()
	await _clock_ownership()
	await _allocations()
	finish()


## Two 2-bar segments (a = 0.25, b = 0.5) in states calm and action.
func _music(seed := 5) -> WaveGraphMusic:
	var m := WaveGraphMusic.new()
	m.random_seed = seed
	m.add_parameter("intensity", 0.0, 0.0, 1.0)
	m.add_segment("a", 2)
	m.add_stem("a", "main", LEVEL_A)
	m.add_segment("b", 2)
	m.add_stem("b", "main", LEVEL_B)
	m.add_state("calm")
	m.add_to_playlist("calm", "a")
	m.add_state("action")
	m.add_to_playlist("action", "b")
	return m


func _events(m: WaveGraphMusic, type: String) -> Array:
	return m.poll().filter(func(e: Dictionary) -> bool: return e.type == type)


func _clock() -> void:
	var m := _music()
	check("music compiles", m.compile(), str(m.get_diagnostics()))
	m.render_music(int(rate * 9.0))
	var events := m.poll()
	var beats := events.filter(func(e: Dictionary) -> bool: return e.type == "beat")
	var bars := events.filter(func(e: Dictionary) -> bool: return e.type == "bar")
	var segs := events.filter(func(e: Dictionary) -> bool: return e.type == "segment_started")
	var exact := beats.size() == 18
	for i in beats.size():
		exact = exact and beats[i].frame == i * spb and beats[i].beat == i % 4 + 1 and beats[i].bar == (i % 8) / 4 + 1
	check("beats land on exact frames at 120 BPM (a 2-bar loop, 9 s)", exact, "%d beats, first frames %s" % [beats.size(), beats.slice(0, 3).map(func(e: Dictionary) -> int: return e.frame)])
	check("bars every 4 beats", bars.size() == 5 and bars.all(func(e: Dictionary) -> bool: return e.frame % (4 * spb) == 0), str(bars.map(func(e: Dictionary) -> int: return e.frame)))
	check("the playlist loops on the exit cue", segs.size() == 3 and segs[1].frame == 8 * spb and segs[2].frame == 16 * spb, str(segs.map(func(e: Dictionary) -> int: return e.frame)))
	var states := events.filter(func(e: Dictionary) -> bool: return e.type == "state_changed")
	check("playback starts in the initial state", states.size() == 1 and states[0].to == "calm" and states[0].frame == 0, str(states))

	# 3/4 at 90 BPM.
	var w := _music()
	w.set_segment_property("a", "beats_per_bar", 3)
	w.set_segment_property("a", "bpm", 90.0)
	w.render_music(int(rate * 4.0))
	var wb := _events(w, "beat")
	var fpb := rate * 60.0 / 90.0
	var ok := wb.size() == 6
	for i in wb.size():
		ok = ok and wb[i].frame == roundi(i * fpb) and wb[i].beat == i % 3 + 1
	check("3/4 at 90 BPM: beats and bars where they should be", ok, str(wb.map(func(e: Dictionary) -> String: return "%d:%d.%d" % [e.frame, e.bar, e.beat])))


func _tempo_map() -> void:
	var m := _music()
	m.add_tempo_point("a", 0.0, 120.0, true)
	m.add_tempo_point("a", 4.0, 60.0)
	var t: PackedFloat64Array = m.get_segment_beat_times("a")
	# Linear BPM ramp: t(b) = 60 / k * ln(bpm(b) / bpm0), k = -15 BPM per beat.
	var expect4 := 60.0 / -15.0 * log(60.0 / 120.0)
	check("tempo ramp: beat 4 lands at the integral of the ramp", absf(t[4] - expect4) < 1e-9, "%.6f vs %.6f" % [t[4], expect4])
	check("tempo after the ramp is constant", absf((t[5] - t[4]) - 1.0) < 1e-9, "%.6f" % (t[5] - t[4]))
	m.render_music(int(rate * 4.0))
	var beats := _events(m, "beat")
	check("ramped beats are reported on their frames", beats.size() >= 5 and beats[4].frame == roundi(expect4 * rate), str(beats.map(func(e: Dictionary) -> int: return e.frame)))


func _level(f: PackedVector2Array, i: int) -> float:
	return f[i].x


static func _first_above(f: PackedVector2Array, from: int, threshold: float) -> int:
	for i in range(from, f.size()):
		if f[i].x > threshold:
			return i
	return -1


func _transitions() -> void:
	# Default rule: next bar. Requested at 1.3 s, lands on 2.0 s.
	var m := _music()
	var out := m.render_music(int(rate * 3.0), [{"frame": int(rate * 1.3), "state": "action"}])
	var ev := m.poll()
	var sc := ev.filter(func(e: Dictionary) -> bool: return e.type == "state_changed" and e.to == "action")
	var s := 4 * spb
	check("a state change waits for the next bar line", sc.size() == 1 and sc[0].frame == s, str(sc))
	check("the new segment's audio starts on the bar frame", absf(_level(out, s - 1) - 0.25) < 0.01 and _first_above(out, s - 8, 0.5) == s + latency, "first frame above 0.5: %d, bar %d + latency %d" % [_first_above(out, s - 8, 0.5), s, latency])
	check("the old segment is cut with a short fade", absf(_level(out, s + int(rate * 0.01)) - 0.5) < 0.01, "%.3f" % _level(out, s + int(rate * 0.01)))

	# Per-rule sync points: beat, marker, two bars, immediate.
	var cases := [["beat", {}, 3 * spb], ["marker", {"marker": "drop"}, 6 * spb], ["bars", {"bars": 2}, 8 * spb], ["immediate", {}, int(rate * 1.3)]]
	for c in cases:
		var mm := _music()
		mm.add_marker("a", "drop", 6.0)
		var i := mm.add_transition("calm", "action")
		mm.set_transition_property(i, "sync", c[0])
		for k in c[1]:
			mm.set_transition_property(i, k, c[1][k])
		mm.render_music(int(rate * 5.0), [{"frame": int(rate * 1.3), "state": "action"}])
		var got := _events(mm, "segment_started").filter(func(e: Dictionary) -> bool: return e.segment == "b")
		check("sync %s lands on frame %d" % [c[0], c[2]], got.size() >= 1 and got[0].frame == c[2], str(got))

	# Fades and a bridge: calm -> fill (1 bar) -> action.
	var f := _music()
	f.add_segment("fill", 1)
	f.add_stem("fill", "main", HIT)
	var t := f.add_transition("calm", "action")
	f.set_transition_property(t, "bridge", "fill")
	f.set_transition_property(t, "fade_out_ms", 100.0)
	out = f.render_music(int(rate * 5.0), [{"frame": int(rate * 0.2), "state": "action"}])
	var segs := _events(f, "segment_started").map(func(e: Dictionary) -> String: return "%s@%d" % [e.segment, e.frame])
	check("a bridge plays between the states, then the playlist", segs == ["a@0", "fill@%d" % (4 * spb), "b@%d" % (8 * spb)], str(segs))
	var mid := 4 * spb + int(rate * 0.05)
	check("fade out: the old segment is halfway down after 50 ms", absf(_level(out, mid) - (0.2 + 0.125)) < 0.01, "%.3f" % _level(out, mid))

	# Asking for the current state again cancels a pending change.
	var r := _music()
	r.render_music(int(rate * 5.0), [{"frame": int(rate * 0.5), "state": "action"}, {"frame": int(rate * 1.0), "state": "calm"}])
	var rs := _events(r, "segment_started").map(func(e: Dictionary) -> String: return e.segment)
	check("changing back before the sync point cancels the change", rs == ["a", "a"], str(rs))


func _aligned_stems() -> void:
	var m := WaveGraphMusic.new()
	m.add_segment("t", 2)
	m.add_stem("t", "tone", TONE)
	m.add_stem("t", "inverse", TONE_INV)
	m.add_segment("a", 2)
	m.add_stem("a", "main", LEVEL_A)
	m.add_state("calm")
	m.add_to_playlist("calm", "a")
	m.add_state("tones")
	m.add_to_playlist("tones", "t")
	var i := m.add_transition("*", "tones")
	m.set_transition_property(i, "sync", "immediate")
	m.set_transition_property(i, "fade_out_ms", 1.0)
	var at := 12345
	var out := m.render_music(int(rate * 6.0), [{"frame": at, "state": "tones"}])
	var residue := 0.0
	for k in range(at + int(rate * 0.01), out.size()):
		residue = maxf(residue, absf(out[k].x))
	check("a stem and its inverse cancel to silence: stems are sample-aligned (entered at frame %d, looped)" % at, residue < 1e-6, "residue %.9f" % residue)
	m.remove_stem("t", "inverse")
	out = m.render_music(int(rate * 1.0), [{"frame": 0, "state": "tones"}])
	check("control: one stem alone is audible", WGTest.peak(out) > 0.3, "%.3f" % WGTest.peak(out))


func _layering() -> void:
	var m := WaveGraphMusic.new()
	m.add_parameter("intensity", 0.0, 0.0, 1.0)
	m.set_parameter_property("intensity", "smoothing_ms", 100.0)
	m.add_segment("s", 2)
	m.add_stem("s", "base", LEVEL_A)
	m.add_stem("s", "layer", LEVEL_B)
	m.set_stem_property("s", "layer", "param", "intensity")
	m.set_stem_property("s", "layer", "curve", [[0.0, 0.0], [1.0, 1.0]])
	m.add_state("play")
	m.add_to_playlist("play", "s")
	var at := int(rate)
	var out := m.render_music(int(rate * 1.5), [{"frame": at, "param": "intensity", "value": 1.0}])
	check("layer silent at intensity 0", absf(_level(out, at - 10) - 0.25) < 1e-3, "%.4f" % _level(out, at - 10))
	check("layer full at intensity 1 after the smoothing time", absf(_level(out, at + int(rate * 0.2)) - 0.75) < 1e-3, "%.4f" % _level(out, at + int(rate * 0.2)))
	var mid := _level(out, at + int(rate * 0.05))
	check("halfway through the 100 ms ramp the layer is about half up", absf(mid - 0.5) < 0.02, "%.4f" % mid)
	var max_step := 0.0
	var monotonic := true
	for k in range(at - 100, at + int(rate * 0.2)):
		var d := _level(out, k + 1) - _level(out, k)
		max_step = maxf(max_step, absf(d))
		monotonic = monotonic and d > -1e-6
	check("the gain change is smooth (no steps, no overshoot)", monotonic and max_step < 0.001, "max step %.5f" % max_step)
	check("parameters/intensity is a player parameter", m.get_parameters().size() == 1 and m.get_parameters()[0].name == "intensity")


func _stinger() -> void:
	var m := _music()
	m.add_stinger("hit", HIT)
	var at := int(rate * 0.7)
	var out := m.render_music(int(rate * 2.0), [{"frame": at, "stinger": "hit"}])
	var st := _events(m, "stinger_played")
	check("a stinger waits for the next beat", st.size() == 1 and st[0].frame == 2 * spb, str(st))
	var on := _first_above(out, 2 * spb - 8, 0.35)
	check("the stinger sounds from the beat frame", absf(_level(out, 2 * spb - 1) - 0.25) < 1e-3 and on == 2 * spb + latency and absf(_level(out, on + 10) - 0.45) < 1e-3, "onset %d, beat %d" % [on, 2 * spb])
	m.set_stinger_property("hit", "sync", "bar")
	m.render_music(int(rate * 3.0), [{"frame": at, "stinger": "hit"}])
	st = _events(m, "stinger_played")
	check("a bar stinger waits for the next bar", st.size() == 1 and st[0].frame == 4 * spb, str(st))


func _shuffle_order(seed: int) -> Array:
	var m := WaveGraphMusic.new()
	m.random_seed = seed
	m.add_state("shuffle")
	m.set_state_property("shuffle", "mode", "random")
	for n in ["s1", "s2", "s3", "s4"]:
		m.add_segment(n, 1)
		m.add_stem(n, "main", LEVEL_A)
		m.add_to_playlist("shuffle", n)
	m.render_music(int(rate * 2.0 * 24 + 10))
	return _events(m, "segment_started").map(func(e: Dictionary) -> String: return e.segment)


func _random_playlist() -> void:
	var a := _shuffle_order(11)
	var repeats := 0
	for i in range(1, a.size()):
		repeats += 1 if a[i] == a[i - 1] else 0
	var used := {}
	for s in a:
		used[s] = true
	check("random playlist: 25 segments, never the same twice in a row", a.size() == 25 and repeats == 0, "%d segments, %d repeats" % [a.size(), repeats])
	check("random playlist uses every segment", used.size() == 4, str(used.keys()))
	check("same seed, same order", _shuffle_order(11) == a)
	check("another seed, another order", _shuffle_order(12) != a)


func _example_music() -> WaveGraphMusic:
	var m := _music()
	m.set_segment_property("a", "entry_beats", 1.0)
	m.set_segment_property("a", "color", "#ff8800") # unknown key: kept
	m.add_tempo_point("a", 4.0, 90.0, true)
	m.add_marker("a", "drop", 6.0)
	m.set_stem_property("a", "main", "volume_db", -3.5)
	m.add_stem("b", "layer", LEVEL_A)
	m.set_stem_property("b", "layer", "param", "intensity")
	m.set_stem_property("b", "layer", "curve", [[0.0, 0.0], [0.5, 0.2], [1.0, 1.0]])
	var t := m.add_transition("calm", "action")
	m.set_transition_property(t, "sync", "marker")
	m.set_transition_property(t, "marker", "drop")
	m.set_transition_property(t, "fade_in_ms", 20.0)
	m.add_stinger("hit", HIT)
	m.set_stinger_property("hit", "volume_db", -6.0)
	m.set_state_property("action", "mode", "random")
	return m


func _round_trip() -> void:
	var m := _example_music()
	var text := m.to_text()
	var n := WaveGraphMusic.new()
	check("from_text reads to_text", n.from_text(text) == OK)
	check("text round trip is byte-identical", n.to_text() == text)
	check("the text matches the committed fixture (shared with the portable build)", FileAccess.get_file_as_string(EXAMPLE_TEXT) == text)
	check("unknown keys are kept", n.get_segment("a").get("color", "") == "#ff8800")
	var path := "user://step28_roundtrip.wavemusic"
	check("ResourceSaver writes .wavemusic", ResourceSaver.save(m, path) == OK)
	var loaded := ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE) as WaveGraphMusic
	check("ResourceLoader reads it back as WaveGraphMusic", loaded != null and loaded.to_text() == text)
	check("the file is plain text", FileAccess.get_file_as_string(path).begins_with("{"))
	check("dependencies list the clips", Array(loaded.get_clip_paths()) == [LEVEL_A, LEVEL_B, HIT] if loaded else false, str(loaded.get_clip_paths() if loaded else []))
	DirAccess.remove_absolute(ProjectSettings.globalize_path(path))
	check("the example-like document compiles without warnings", m.compile() and m.get_diagnostics().is_empty(), str(m.get_diagnostics()))


func _editing_api() -> void:
	var m := _example_music()
	check("rename_segment follows into playlists and bridges", m.rename_segment("a", "intro") and Array(m.get_state_info("calm").playlist) == ["intro"])
	check("rename_state follows into transitions", m.rename_state("calm", "explore") and m.get_transitions()[0].from == "explore")
	check("rename_parameter follows into stems", m.rename_parameter("intensity", "heat") and m.get_stems("b")[1].param == "heat")
	check("rename_marker follows into transitions", m.rename_marker("intro", "drop", "peak") and m.get_transitions()[0].marker == "peak")
	check("names must be identifiers and unique", not m.add_segment("b") and not m.add_state("bad name"))
	var specific := m.add_transition("*", "action")
	check("find_transition picks the most specific rule", m.find_transition("explore", "action").index == 0 and m.find_transition("other", "action").index == specific)
	check("find_transition falls back to the default rule", m.find_transition("action", "explore").index == -1 and m.find_transition("action", "explore").sync == "bar")
	m.remove_segment("intro")
	check("remove_segment empties it from playlists", m.get_state_info("explore").playlist.is_empty() and not m.has_segment("intro"))
	m.remove_state("action")
	check("remove_state drops its transitions", m.get_transitions().is_empty())
	check("get_segment lists stems, markers and length", m.get_segment("b").stems.size() == 2 and absf(float(m.get_segment("b").length_seconds) - 4.0) < 1e-9)
	var bad := WaveGraphMusic.new()
	check("music without states can't play", not bad.compile() and bad.get_diagnostics()[0].severity == "error")


func _example() -> void:
	var m := ResourceLoader.load("res://examples/music/music.wavemusic", "", ResourceLoader.CACHE_MODE_IGNORE) as WaveGraphMusic
	check("the music example loads and compiles cleanly", m != null and m.compile() and m.get_diagnostics().is_empty(), str(m.get_diagnostics()) if m else "")
	if m == null:
		return
	m.random_seed = 4
	m.render_music(int(rate * 12.0), [{"frame": int(rate * 1.0), "state": "combat"}, {"frame": int(rate * 1.0), "stinger": "hit"}, {"frame": int(rate * 7.0), "state": "explore"}])
	var ev := m.poll()
	var segs := ev.filter(func(e: Dictionary) -> bool: return e.type == "segment_started").map(func(e: Dictionary) -> String: return "%s@%.1f" % [e.segment, e.time])
	check("example: explore -> fill on the next bar -> combat; back to explore at the half marker", segs.size() >= 4 and segs[1] == "fill@2.0" and segs[2] == "combat@4.0" and segs[3].begins_with("explore") and segs[3].ends_with("@8.0"), str(segs))
	check("example: the hit stinger lands on the next beat", ev.any(func(e: Dictionary) -> bool: return e.type == "stinger_played" and e.frame == 2 * spb))


## nodes: [type, props]; wires: [from, pin, to, pin].
func _graph(nodes: Array, wires: Array) -> WaveGraph:
	var g := WaveGraph.new()
	var ids := []
	for n in nodes:
		var id := g.add_node(n[0], Vector2(ids.size() * 200, 0))
		for k in n[1]:
			g.set_node_property(id, k, n[1][k])
		ids.append(id)
	for w in wires:
		var err := g.connect_pins(ids[w[0]], w[1], ids[w[2]], w[3])
		assert(err == "", "wire %s: %s" % [w, err])
	g.random_seed = 3
	return g


## Frames where the hit clip starts (first frame above half its level after silence), minus the decoding latency.
func _onsets(f: PackedVector2Array) -> Array:
	var out := []
	var quiet := true
	for i in range(f.size()):
		var v := absf(f[i].x)
		if quiet and v > 0.1:
			out.append(i - latency)
			quiet = false
		elif v < 1e-5:
			quiet = true
	return out


func _graph_nodes() -> void:
	# Music Clock (no music playing: its own clock), bars at 100 BPM -> a hit each bar.
	var bar := roundi(4 * rate * 60.0 / 100.0)
	var g := _graph([["music_clock", {"bpm": 100.0}], ["random_clip", {"sets": [{"clips": [HIT]}]}], ["play_clip", {}], ["output", {"hold": true}]],
		[[0, "bar", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	check("graph with Music Clock compiles", g.compile(), str(g.get_diagnostics()))
	var on := _onsets(g.render_voice({}, bar * 3 + 100))
	check("Music Clock bars land on exact frames (own clock, 100 BPM)", on == [0, bar, 2 * bar, 3 * bar], "%s, expected multiples of %d" % [on, bar])
	var c := _graph([["music_clock", {"bpm": 120.0}], ["random_clip", {"sets": [{"clips": [HIT]}]}], ["play_clip", {}], ["output", {"hold": true}]],
		[[0, "beat", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	on = _onsets(c.render_voice({}, spb * 4 + 10))
	check("Music Clock beats land on exact frames (own clock, 120 BPM)", on == [0, spb, 2 * spb, 3 * spb, 4 * spb], str(on))

	# Quantize: a trigger at 300 ms (or 600 ms) waits for the grid.
	var cases := [["beat", 300.0, spb], ["bar", 600.0, 4 * spb], ["division", 300.0, roundi(rate * 0.375)], ["beat", 500.0, spb]]
	for q in cases:
		var qg := _graph([["on_play", {}], ["trigger_delay", {"time": q[1]}], ["quantize", {"grid": q[0], "bpm": 120.0, "division": 4.0}], ["random_clip", {"sets": [{"clips": [HIT]}]}], ["play_clip", {}], ["output", {}]],
			[[0, "fire", 1, "trigger"], [1, "fire", 2, "trigger"], [2, "fire", 3, "pick"], [3, "picked", 4, "play"], [3, "clip", 4, "clip"], [4, "audio", 5, "audio"]])
		check("quantize %s compiles" % q[0], qg.compile(), str(qg.get_diagnostics()))
		var qo := _onsets(qg.render_voice({}, int(rate * 3.0)))
		check("Quantize %s: a trigger at %d ms plays on frame %d" % [q[0], q[1], q[2]], qo == [q[2]], str(qo))
	# Block-size independence.
	var bg := _graph([["music_clock", {"bpm": 133.0}], ["random_clip", {"sets": [{"clips": [HIT]}]}], ["play_clip", {}], ["output", {"hold": true}]],
		[[0, "beat", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	var ref := bg.render_voice({}, int(rate * 2.0))
	bg.block_size = 64
	check("Music Clock output is identical at block sizes 256 and 64", bg.render_voice({}, int(rate * 2.0)) == ref)


func _live() -> void:
	# Real playback: signals arrive on the main thread, and graphs follow the music's clock.
	var m := _music()
	m.set_segment_property("a", "bpm", 100.0)
	var player := AudioStreamPlayer.new()
	player.stream = m
	player.volume_db = -60.0
	add_child(player)
	var got := {"beat": 0, "bar": 0, "state": [], "segment": []}
	m.beat.connect(func(_bar: int, _beat: int) -> void: got.beat += 1)
	m.bar.connect(func(_bar: int) -> void: got.bar += 1)
	m.state_changed.connect(func(from: String, to: String) -> void: got.state.append(to))
	m.segment_started.connect(func(seg: String, _st: String) -> void: got.segment.append(seg))
	var g := _graph([["music_clock", {"bpm": 120.0}], ["random_clip", {"sets": [{"clips": [HIT]}]}], ["play_clip", {}], ["output", {"hold": true}]],
		[[0, "beat", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	g.set_inspect(true)
	var gp := AudioStreamPlayer.new()
	gp.stream = g
	add_child(gp)
	player.play()
	await wait_seconds(0.3)
	gp.play()
	await wait_seconds(1.5)
	var clock := WaveGraphMusic.get_active_clock()
	check("the playing music owns the shared clock", clock.valid and absf(clock.bpm - 100.0) < 0.01, str(clock))
	var pos := m.get_position()
	check("get_position reports segment, state, bar, beat and BPM", pos.playing and pos.segment == "a" and pos.state == "calm" and pos.bar >= 1 and pos.beat >= 1 and absf(pos.bpm - 100.0) < 0.01, str(pos))
	check("beat and bar signals arrive on the main thread", got.beat >= 2 and got.bar >= 1 and got.state == ["calm"] and got.segment == ["a"], str(got))
	var values := g.get_pin_values()
	var bpm_key := ""
	for k in values:
		if String(k).ends_with(":bpm"):
			bpm_key = k
	check("a Music Clock node in another graph follows the music's BPM", bpm_key != "" and absf(values[bpm_key] - 100.0) < 0.01, str(values))
	m.set_state("action")
	# The change lands on the next bar line (one 4/4 bar at 100 BPM = 2.4 s);
	# poll for it, allowing a bar plus a margin (wider on CI).
	var deadline := Time.get_ticks_msec() + int(1000.0 * time_budget(4.0 * 60.0 / 100.0 + 1.0))
	while not (m.get_state() == "action" and got.state.size() >= 2) and Time.get_ticks_msec() < deadline:
		await get_tree().process_frame
	await wait_seconds(0.1)
	check("set_state() on the resource changes the playing music", m.get_state() == "action" and got.state == ["calm", "action"], "%s %s" % [m.get_state(), got.state])
	player.stop()
	await wait_seconds(0.3)
	check("stopping the music gives the clock back", not WaveGraphMusic.get_active_clock().valid)
	values = g.get_pin_values()
	check("the Music Clock node falls back to its own BPM", absf(values.get(bpm_key, 0.0) - 120.0) < 0.01, str(values))
	gp.stop()
	player.queue_free()
	gp.queue_free()


## 2.0.1 audit fixes: out-of-range documents can't crash or hang the audio
## thread, and a finished playlist can be restarted.
func _limit_sync_bars() -> void:
	# Huge sync bars used to overflow the beat step (a negative index on the audio thread).
	var m := _music()
	var i := m.add_transition("calm", "action")
	m.set_transition_property(i, "sync", "bars")
	m.set_transition_property(i, "bars", 2147483647)
	m.add_stinger("hit", HIT)
	m.set_stinger_property("hit", "sync", "bars")
	m.set_stinger_property("hit", "bars", 1.0e12)
	check("transition and stinger bars are clamped to 4096", m.get_transitions()[i].bars == 4096 and m.get_stingers()[0].bars == 4096, "%s %s" % [m.get_transitions()[i].bars, m.get_stingers()[0].bars])
	m.render_music(int(rate * 5.0), [{"frame": int(rate * 0.5), "stinger": "hit"}, {"frame": int(rate * 1.3), "state": "action"}])
	var got := _events(m, "segment_started").filter(func(e: Dictionary) -> bool: return e.segment == "b")
	check("a bars sync longer than the segment lands on its exit cue", got.size() == 1 and got[0].frame == 8 * spb, str(got))


func _limit_tempo() -> void:
	# A huge tempo-point BPM used to make zero-length beats and spin the audio thread forever.
	var t := _music()
	t.set_segment_property("a", "tempo", [{"beat": 0.0, "bpm": 1.0e12}, {"beat": 4.0, "bpm": -50.0}])
	var times: PackedFloat64Array = t.get_segment_beat_times("a")
	check("tempo-point BPM is clamped to 1..999", times.size() == 9 and absf(times[1] - 60.0 / 999.0) < 1e-9 and absf(times[5] - times[4] - 60.0) < 1e-9, str(times))
	var fast := _music()
	fast.set_segment_property("a", "tempo", [{"beat": 0.0, "bpm": 1.0e12}])
	fast.render_music(int(rate * 1.0))
	var beats := _events(fast, "beat")
	check("a clamped 999 BPM segment plays and loops", beats.size() >= 16 and beats[1].frame == roundi(rate * 60.0 / 999.0), "%d beats" % beats.size())


func _limit_segment_size() -> void:
	# Huge segments used to overflow bars x beats (an uncaught exception or GB tables).
	var big := _music()
	big.set_segment_property("a", "bars", 2147483647)
	check("segment bars are clamped to 10000", big.get_segment("a").bars == 10000, str(big.get_segment("a").bars))
	check("add_segment clamps bars too", big.add_segment("huge", 2147483647) and big.get_segment("huge").bars == 10000)
	var pts := []
	for k in 1100:
		pts.append({"beat": float(k + 1), "bpm": 100.0 + k % 50})
	big.set_segment_property("b", "tempo", pts)
	check("a segment keeps at most 1024 tempo points", big.get_segment("b").tempo.size() == 1024, str(big.get_segment("b").tempo.size()))
	check("add_tempo_point refuses a 1025th point", not big.add_tempo_point("b", 5000.0, 120.0))
	check("the clamped document compiles", big.compile(), str(big.get_diagnostics()))


func _limit_volume() -> void:
	# Stem and stinger levels are clamped to -80..+24 dB.
	var v := _music()
	v.set_stem_property("a", "main", "volume_db", 1.0e6)
	v.add_stinger("hit", HIT)
	v.set_stinger_property("hit", "volume_db", -1.0e9)
	check("stem and stinger volume_db are clamped to -80..+24 dB", v.get_stems("a")[0].volume_db == 24.0 and v.get_stingers()[0].volume_db == -80.0, "%s %s" % [v.get_stems("a")[0].volume_db, v.get_stingers()[0].volume_db])
	var loud := _level(v.render_music(4096), 2048)
	check("a +24 dB stem plays at +24 dB (finite)", absf(loud - 0.25 * db_to_linear(24.0)) < 0.01, "%.4f" % loud)


func _restart_finished() -> void:
	# A finished non-looping playlist restarts when its state is asked for again.
	var once := _music()
	once.set_state_property("calm", "loop", false)
	once.render_music(int(rate * 6.0), [{"frame": int(rate * 5.0), "state": "calm"}])
	var segs := _events(once, "segment_started")
	check("set_state(same) restarts a finished non-looping playlist", segs.size() == 2 and segs[1].frame == int(rate * 5.0), str(segs))


## True as soon as p_ok returns true, false after p_timeout seconds.
func _until(p_ok: Callable, p_timeout := 2.0) -> bool:
	var end := Time.get_ticks_msec() + int(p_timeout * 1000.0)
	while not p_ok.call():
		if Time.get_ticks_msec() >= end:
			return false
		await get_tree().process_frame
	return true


## 2.0.1 audit fixes: who owns the shared clock, and when it counts as valid.
func _clock_ownership() -> void:
	var older := _music()
	older.set_segment_property("a", "bpm", 90.0)
	var newer := _music()
	newer.set_segment_property("a", "bpm", 140.0)
	var p1 := AudioStreamPlayer.new()
	p1.stream = older
	p1.volume_db = -60.0
	add_child(p1)
	var p2 := AudioStreamPlayer.new()
	p2.stream = newer
	p2.volume_db = -60.0
	add_child(p2)
	var g := _graph([["music_clock", {"bpm": 120.0}], ["random_clip", {"sets": [{"clips": [HIT]}]}], ["play_clip", {}], ["output", {"hold": true}]],
		[[0, "beat", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
	g.set_inspect(true)
	var gp := AudioStreamPlayer.new()
	gp.stream = g
	gp.volume_db = -60.0
	add_child(gp)
	# Stops and pauses reach the audio thread asynchronously, so each check
	# waits (up to a couple of seconds) for its condition instead of a fixed time.
	var clock_is := func(bpm: float) -> Callable:
		return func() -> bool:
			var r := WaveGraphMusic.get_active_clock()
			return r.valid and absf(r.bpm - bpm) < 0.01
	p1.play()
	await wait_seconds(0.2)
	p2.play()
	gp.play()
	check("the newest playing music owns the clock", await _until(clock_is.call(140.0)), str(WaveGraphMusic.get_active_clock()))

	var bpm_key := ""
	await wait_seconds(0.1)
	for k in g.get_pin_values():
		if String(k).ends_with(":bpm"):
			bpm_key = k
	var pin_is := func(bpm: float) -> Callable:
		return func() -> bool: return bpm_key != "" and absf(g.get_pin_values().get(bpm_key, 0.0) - bpm) < 0.01
	p2.stream_paused = true
	var stale := func() -> bool:
		var r := WaveGraphMusic.get_active_clock()
		return not r.valid and r.owner != 0
	check("a paused music's frozen clock reads as invalid (stale)", await _until(stale), str(WaveGraphMusic.get_active_clock()))
	check("the Music Clock node falls back to its own BPM while the music is paused", await _until(pin_is.call(120.0)), str(g.get_pin_values()))
	p2.stream_paused = false
	check("unpaused, the clock is valid again", await _until(clock_is.call(140.0)), str(WaveGraphMusic.get_active_clock()))

	p2.stop()
	check("when the newest music stops, the music still playing takes the clock over", await _until(clock_is.call(90.0)), str(WaveGraphMusic.get_active_clock()))
	check("a Music Clock node follows the music that took over", await _until(pin_is.call(90.0)), str(g.get_pin_values()))

	var offline := _music()
	offline.render_music(int(rate * 0.5))
	offline.poll()
	check("render_music (offline) doesn't take the live clock", WaveGraphMusic.get_active_clock().owner != 0 and await _until(clock_is.call(90.0)), str(WaveGraphMusic.get_active_clock()))
	p1.stop()
	check("with every music stopped nobody owns the clock", await _until(func() -> bool: return WaveGraphMusic.get_active_clock().owner == 0), str(WaveGraphMusic.get_active_clock()))
	gp.stop()
	p1.queue_free()
	p2.queue_free()
	gp.queue_free()


func _allocations() -> void:
	# Offline: every _mix call is audited (render_music calls _mix like the server would).
	var m := _example_music()
	m.set_state_property("calm", "mode", "random")
	m.add_segment("c", 1)
	m.add_stem("c", "main", LEVEL_B)
	m.add_to_playlist("calm", "c")
	var actions := []
	for i in 40:
		var f := int(rate * 0.25 * i)
		actions.append({"frame": f, "state": ["calm", "action"][i % 2]})
		actions.append({"frame": f + 100, "stinger": "hit"})
		actions.append({"frame": f + 200, "param": "intensity", "value": float(i % 3) / 2.0})
	m.compile()
	WaveGraph.reset_mix_stats()
	m.render_music(int(rate * 12.0), actions)
	var stats := WaveGraph.get_mix_stats()
	if not stats.audit:
		print("STEP28 note: not an audit build; allocation count not checked")
		check("the music mix callback ran", stats.calls > 0)
		return
	# Positive control: the audit must catch a deliberate allocation.
	WaveGraph.reset_mix_stats()
	WaveGraph.set_audit_force_allocation(true)
	m.render_music(4096)
	WaveGraph.set_audit_force_allocation(false)
	check("audit catches a deliberate allocation in the music callback", WaveGraph.get_mix_stats().allocations > 0)
	WaveGraph.reset_mix_stats()
	m.render_music(int(rate * 12.0), actions)
	stats = WaveGraph.get_mix_stats()
	check("zero allocations in the music mix (state changes, stingers, layers; offline)", stats.allocations == 0, "%d allocations in %d calls" % [stats.allocations, stats.calls])
	# Live: music and a graph with Music Clock and Quantize through the audio server.
	var player := AudioStreamPlayer.new()
	player.stream = m
	player.volume_db = -60.0
	add_child(player)
	var g := _graph([["music_clock", {}], ["quantize", {"grid": "division"}], ["random_clip", {"sets": [{"clips": [HIT]}]}], ["play_clip", {}], ["output", {"hold": true}]],
		[[0, "beat", 1, "trigger"], [1, "fire", 2, "pick"], [2, "picked", 3, "play"], [2, "clip", 3, "clip"], [3, "audio", 4, "audio"]])
	var gp := AudioStreamPlayer.new()
	gp.stream = g
	gp.volume_db = -60.0
	add_child(gp)
	player.play()
	gp.play()
	await wait_seconds(0.2)
	WaveGraph.reset_mix_stats()
	for i in 12:
		m.set_state(["action", "calm"][i % 2])
		m.play_stinger("hit")
		player.set("parameters/intensity", float(i % 2))
		await wait_seconds(0.25)
	stats = WaveGraph.get_mix_stats()
	check("zero allocations in the mix with music and a synced graph playing (live)", stats.calls > 0 and stats.allocations == 0, "%d allocations in %d calls" % [stats.allocations, stats.calls])
	player.stop()
	gp.stop()
