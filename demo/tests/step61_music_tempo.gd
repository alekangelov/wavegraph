extends WGTest
## Tempo from gameplay (WaveGraphMusic.set_tempo, runtime wg_music_set_tempo):
## a pushed tempo moves the beats onto the new grid from the first frame, a
## ramp lands between the two tempos, set_tempo(0) goes back to the authored
## tempo, "resample" mode moves a stem's pitch with the tempo and "clock" mode
## keeps it, a live playback and the shared music clock report the heard tempo.

const TONE := "res://tests/fixtures/music/tone.wav"
const LEVEL_A := "res://tests/fixtures/music/level_a.wav"

var rate := 44100.0


func _ready() -> void:
	test_name = "STEP61"
	rate = AudioServer.get_mix_rate()
	_pushed()
	_ramp_and_release()
	_modes()
	await _live()
	finish()


func _music(clip := LEVEL_A) -> WaveGraphMusic:
	var m := WaveGraphMusic.new()
	m.add_segment("a", 2)
	m.add_stem("a", "main", clip)
	m.add_state("s")
	m.add_to_playlist("s", "a")
	return m


func _beats(m: WaveGraphMusic) -> Array:
	return m.poll().filter(func(e: Dictionary) -> bool: return e.type == "beat").map(func(e: Dictionary) -> int: return e.frame)


func _pushed() -> void:
	var m := _music()
	m.render_music(int(rate * 4.0), [{"frame": 0, "tempo": 150.0}])
	var b := _beats(m)
	var fpb := rate * 60.0 / 150.0
	var ok := b.size() == 10
	for i in b.size():
		ok = ok and absi(b[i] - roundi(i * fpb)) <= 1
	check("150 BPM pushed from frame 0: a beat every 0.4 s", ok, str(b))
	m.set_tempo(150.0)
	check("get_tempo", is_equal_approx(m.get_tempo(), 150.0), str(m.get_tempo()))
	m.render_music(int(rate * 2.0))
	var b2 := _beats(m)
	check("set_tempo before a render: it starts at that tempo", b2.size() >= 3 and absi(b2[2] - roundi(2.0 * fpb)) <= 1, str(b2))
	m.set_tempo(0.0)
	m.render_music(int(rate * 2.0))
	var b3 := _beats(m)
	check("set_tempo(0): back to the authored 120 BPM", b3.size() >= 3 and b3[2] == roundi(rate), str(b3))


func _ramp_and_release() -> void:
	var m := _music()
	m.render_music(int(rate * 8.0), [{"frame": int(rate), "tempo": 180.0, "ramp": 2.0}])
	var b := _beats(m)
	var last: int = b[b.size() - 1] - b[b.size() - 2] if b.size() > 2 else 0
	check("ramp 120 -> 180 over 2 s: 180 BPM after it", absi(last - roundi(rate / 3.0)) <= 1, str(b))
	check("the ramp lands between the tempos", b.size() > 16 and b.size() < 27, "%d beats in 8 s" % b.size())
	m.render_music(int(rate * 6.0), [{"frame": 0, "tempo": 90.0}, {"frame": int(rate * 2.0), "tempo": 0.0, "ramp": 1.0}])
	var r := _beats(m)
	var gap: int = r[r.size() - 1] - r[r.size() - 2] if r.size() > 2 else 0
	check("released over 1 s: back to 120 BPM", absi(gap - roundi(rate / 2.0)) <= 1, str(r))


static func _frequency(f: PackedVector2Array, from: int, to: int) -> float:
	var first := -1.0
	var last := -1.0
	var n := 0
	for i in range(from + 1, to):
		var a := f[i - 1].x
		var b := f[i].x
		if a <= 0.0 and b > 0.0:
			var x := float(i - 1) + (-a) / (b - a)
			if first < 0.0:
				first = x
			else:
				n += 1
			last = x
	return float(n) / (last - first) if n > 0 else 0.0


func _modes() -> void:
	var m := _music(TONE)
	var base := _frequency(m.render_music(int(rate * 1.5)), int(rate * 0.2), int(rate * 1.2))
	check("tempo mode is clock by default", m.get_tempo_mode() == "clock", m.get_tempo_mode())
	var clock := _frequency(m.render_music(int(rate * 1.5), [{"frame": 0, "tempo": 150.0}]), int(rate * 0.2), int(rate * 1.2))
	check("set_tempo_mode(\"resample\")", m.set_tempo_mode("resample") and m.get_tempo_mode() == "resample")
	var res := _frequency(m.render_music(int(rate * 1.5), [{"frame": 0, "tempo": 150.0}]), int(rate * 0.2), int(rate * 1.2))
	check("clock mode: the stem keeps its pitch", base > 0.0 and absf(clock / base - 1.0) < 0.002, "%.5f / %.5f" % [clock, base])
	check("resample mode: the stem's pitch follows the tempo (x1.25)", base > 0.0 and absf(res / base - 1.25) < 0.003, "%.5f / %.5f" % [res, base])
	m.set_tempo_mode("clock")


func _live() -> void:
	var m := _music()
	var p := AudioStreamPlayer.new()
	p.stream = m
	add_child(p)
	p.play()
	await get_tree().create_timer(0.3).timeout
	m.set_tempo(140.0, 0.2)
	await get_tree().create_timer(0.8).timeout
	var pos := m.get_position()
	check("a playing music follows set_tempo", absf(float(pos.get("bpm", 0.0)) - 140.0) < 0.01 and absf(float(pos.get("tempo_ratio", 0.0)) - 140.0 / 120.0) < 1e-6, str(pos))
	var clock := WaveGraphMusic.get_active_clock()
	check("the shared music clock carries the heard tempo", clock.get("valid", false) and absf(float(clock.get("bpm", 0.0)) - 140.0) < 0.01, str(clock))
	var pb := p.get_stream_playback() as WaveGraphMusicPlayback
	pb.set_tempo(100.0)
	await get_tree().create_timer(0.3).timeout
	check("one playback's set_tempo", absf(float(pb.get_position().get("bpm", 0.0)) - 100.0) < 0.01, str(pb.get_position()))
	m.set_tempo(0.0)
	p.stop()
	p.queue_free()
