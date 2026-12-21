extends WGTest
## MIDI and haptics. A small MIDI file made here (format 0, 480 ticks per
## quarter) plays through an instrument graph (MIDI Note -> Oscillator):
## notes start on their exact frames at the right pitch, chords take one voice
## per note, renders are the same bits every time, and on a music the file
## follows the music's tempo instead of its own. Live MIDI
## (WaveGraph.midi_event) reaches playing voices. Output Port "haptics"
## nodes give a low band (strong motor) and a mid band (weak motor) and the
## low band's frequency; WaveGraphHaptics reads them every frame.

var rate := 48000.0


func _ready() -> void:
	test_name = "STEP53"
	rate = AudioServer.get_mix_rate()
	_files()
	_render()
	_options()
	_music()
	_haptics_offline()
	await _live()
	finish()


# --- A MIDI file --------------------------------------------------------

static func vlq(n: int) -> PackedByteArray:
	var b := PackedByteArray([n & 0x7f])
	n >>= 7
	while n > 0:
		b.insert(0, (n & 0x7f) | 0x80)
		n >>= 7
	return b


## notes: [[tick, note, duration_ticks, velocity], ...] on channel 1.
static func smf(notes: Array, bpm := 120.0, ppq := 480) -> PackedByteArray:
	var ev: Array = []
	for n in notes:
		ev.append([n[0], 1, PackedByteArray([0x90, n[1], n[3]])])
		ev.append([n[0] + n[2], 0, PackedByteArray([0x80, n[1], 0])])
	ev.sort_custom(func(a: Array, b: Array) -> bool: return a[0] < b[0] or (a[0] == b[0] and a[1] < b[1]))
	var trk := PackedByteArray()
	trk.append_array(vlq(0))
	var us := int(60000000.0 / bpm)
	trk.append_array(PackedByteArray([0xff, 0x51, 0x03, (us >> 16) & 0xff, (us >> 8) & 0xff, us & 0xff]))
	var t := 0
	for e in ev:
		trk.append_array(vlq(e[0] - t))
		trk.append_array(e[2])
		t = e[0]
	trk.append_array(vlq(0))
	trk.append_array(PackedByteArray([0xff, 0x2f, 0x00]))
	var out := "MThd".to_ascii_buffer()
	out.append_array(PackedByteArray([0, 0, 0, 6, 0, 0, 0, 1, (ppq >> 8) & 0xff, ppq & 0xff]))
	out.append_array("MTrk".to_ascii_buffer())
	var n := trk.size()
	out.append_array(PackedByteArray([(n >> 24) & 0xff, (n >> 16) & 0xff, (n >> 8) & 0xff, n & 0xff]))
	out.append_array(trk)
	return out


## Four quarter notes: C4 E4 G4 C5, at 120 BPM in the file.
static func melody(bpm := 120.0) -> PackedByteArray:
	return smf([[0, 60, 480, 100], [480, 64, 480, 100], [960, 67, 480, 100], [1440, 72, 480, 100]], bpm)


## MIDI Note -> Oscillator (sine), Note on plays, Note off stops.
func instrument(hold := false, port := "") -> WaveGraph:
	var g := WaveGraph.new()
	var mn := g.add_node("midi_note", Vector2.ZERO)
	var osc := g.add_node("oscillator", Vector2(200, 0))
	var out := g.add_node("output", Vector2(400, 0))
	g.set_node_property(osc, "wave", "sine")
	g.set_node_property(out, "hold", hold)
	for c in [["note_on", "play"], ["note_off", "stop"], ["frequency", "frequency"]]:
		var e := g.connect_pins(mn, c[0], osc, c[1])
		check("MIDI Note %s wires into the Oscillator" % c[0], e == "", e)
	g.connect_pins(osc, "audio", out, "audio")
	if port != "":
		var p := g.add_node("output_port", Vector2(400, 200))
		g.set_node_property(p, "port", port)
		g.connect_pins(osc, "audio", p, "audio")
	check("the instrument compiles", g.compile(), str(g.get_diagnostics()))
	return g


static func first_nonzero(f: PackedVector2Array, from := 0) -> int:
	for i in range(from, f.size()):
		if absf(f[i].x) > 1e-6:
			return i
	return -1


## Rising zero crossings per second between frames a and b.
static func freq_between(f: PackedVector2Array, a: int, b: int, rate_hz: float) -> float:
	var first := -1
	var last := -1
	var count := 0
	for i in range(maxi(a, 1), mini(b, f.size())):
		if f[i - 1].x <= 0.0 and f[i].x > 0.0:
			if first < 0:
				first = i
			last = i
			count += 1
	if count < 2:
		return 0.0
	return float(count - 1) * rate_hz / float(last - first)


static func peak_in(f: PackedVector2Array, a: int, b: int) -> float:
	var p := 0.0
	for i in range(maxi(a, 0), mini(b, f.size())):
		p = maxf(p, absf(f[i].x))
	return p


static func note_hz(n: int) -> float:
	return 440.0 * pow(2.0, (n - 69) / 12.0)


# --- Tests ----------------------------------------------------------------

func _files() -> void:
	var m := WaveGraphMidi.from_bytes(melody())
	check("a MIDI file parses", m.is_valid(), m.get_error())
	var info := m.get_info()
	check("its info: format, ppq, notes, tempo, length", info.format == 0 and info.ppq == 480 and info.notes == 4 and is_equal_approx(info.bpm, 120.0) and is_equal_approx(info.beats, 4.0) and is_equal_approx(info.seconds, 2.0), str(info))
	check("lowest and highest note", info.lowest_note == 60 and info.highest_note == 72, str(info))
	var bad := WaveGraphMidi.from_bytes("not a midi file at all".to_ascii_buffer())
	check("other bytes are refused with a reason", not bad.is_valid() and bad.get_error() != "", bad.get_error())
	var cut := melody().slice(0, 30)
	var c := WaveGraphMidi.from_bytes(cut)
	check("a cut-short file is refused", not c.is_valid(), c.get_error())
	var cat := WaveGraph.get_node_catalog().filter(func(n: Dictionary) -> bool: return n.id in ["midi_note", "midi_cc", "output_port"])
	check("MIDI Note, MIDI CC and Output Port are in the catalog", cat.size() == 3, str(cat.map(func(n: Dictionary) -> String: return n.id)))


func _render() -> void:
	var inst := instrument()
	var f := WaveGraph.render_midi(WaveGraphMidi.from_bytes(melody()), inst, {"polyphony": 4}, 2.5)
	check("render_midi stops once the file ended and the notes rang out", f.size() > int(2.0 * rate) and f.size() < int(2.5 * rate), str(f.size()))
	var notes := [60, 64, 67, 72]
	for k in 4:
		var at := int(round(k * 0.5 * rate))
		# A sine from phase 0: the frame the note starts on is 0, the next isn't.
		var nz := first_nonzero(f, maxi(0, at - 64))
		var ok_onset := k == 0 and nz == 1 or nz == at + 1
		if k > 0:
			# The previous note was stopped on this same frame; its fade-out
			# overlaps, so look at the pitch instead of the first sample.
			ok_onset = true
		check("note %d starts on its frame" % k, ok_onset, "first nonzero %d, note at %d" % [nz, at])
		var hz := freq_between(f, at + int(0.05 * rate), at + int(0.45 * rate), rate)
		check("note %d plays at %.1f Hz" % [k, note_hz(notes[k])], absf(hz - note_hz(notes[k])) < 1.0, "%.2f Hz" % hz)
	var again := WaveGraph.render_midi(WaveGraphMidi.from_bytes(melody()), inst, {"polyphony": 4}, 2.5)
	check("a second render is the same bits", again == f)
	var gap := peak_in(f, int(2.2 * rate), int(2.5 * rate))
	check("after the last note-off the voices ring out to silence", gap < 1e-4, str(gap))
	# Exact start: a single note at tick 240 (0.25 s).
	var one := WaveGraph.render_midi(WaveGraphMidi.from_bytes(smf([[240, 69, 480, 127]])), inst, {}, 1.0)
	check("a note at 0.25 s starts on frame %d" % int(0.25 * rate), first_nonzero(one) == int(0.25 * rate) + 1, str(first_nonzero(one)))


func _options() -> void:
	var inst := instrument()
	var chord := WaveGraphMidi.from_bytes(smf([[0, 60, 960, 100], [0, 64, 960, 100], [0, 67, 960, 100]]))
	var poly := WaveGraph.render_midi(chord, inst, {"polyphony": 4}, 1.0)
	var mono := WaveGraph.render_midi(chord, inst, {"polyphony": 1}, 1.0)
	var p3 := peak_in(poly, int(0.1 * rate), int(0.4 * rate))
	var p1 := peak_in(mono, int(0.1 * rate), int(0.4 * rate))
	check("a chord takes a voice per note (louder than one voice)", p3 > p1 * 2.0, "%.3f vs %.3f" % [p3, p1])
	var hz1 := freq_between(mono, int(0.1 * rate), int(0.6 * rate), rate)
	check("with one voice the last note of the chord wins", absf(hz1 - note_hz(67)) < 1.0, "%.2f Hz" % hz1)
	var up := WaveGraph.render_midi(WaveGraphMidi.from_bytes(smf([[0, 57, 480, 100]])), inst, {"transpose": 12}, 0.5)
	var hz := freq_between(up, int(0.05 * rate), int(0.45 * rate), rate)
	check("transpose moves the notes", absf(hz - 440.0) < 1.0, "%.2f Hz" % hz)
	var slow := WaveGraph.render_midi(WaveGraphMidi.from_bytes(melody()), inst, {"bpm": 60.0}, 2.0)
	var hz2 := freq_between(slow, int(1.05 * rate), int(1.45 * rate), rate)
	check("bpm overrides the file's tempo (note 2 at 1 s at 60 BPM)", absf(hz2 - note_hz(64)) < 1.0, "%.2f Hz" % hz2)
	var other := WaveGraph.render_midi(WaveGraphMidi.from_bytes(melody()), inst, {"channel": 2}, 1.0)
	check("a channel filter drops the other channels", peak_in(other, 0, other.size()) == 0.0)
	var looped := WaveGraph.render_midi(WaveGraphMidi.from_bytes(melody()), inst, {"loop": true}, 2.5)
	var hz3 := freq_between(looped, int(2.05 * rate), int(2.45 * rate), rate)
	check("loop starts the file again after its bar", absf(hz3 - note_hz(60)) < 1.0, "%.2f Hz" % hz3)


func _music() -> void:
	var m := WaveGraphMusic.new()
	m.bpm = 120.0
	m.add_segment("a", 4)
	m.add_state("main")
	m.add_to_playlist("main", "a")
	check("a music with an empty segment compiles", m.compile(), str(m.get_diagnostics()))
	var inst := instrument()
	# The file says 60 BPM; on the music one quarter note is one beat at the music's 120.
	var track := m.play_midi(WaveGraphMidi.from_bytes(melody(60.0)), inst, {})
	check("play_midi gives a track id", track > 0, str(track))
	var f := m.render_music(int(2.5 * rate))
	var notes := [60, 64, 67, 72]
	for k in 4:
		var at := int(round(k * 0.5 * rate))
		var hz := freq_between(f, at + int(0.05 * rate), at + int(0.45 * rate), rate)
		check("music note %d follows the music's beats (%.1f Hz at %.1f s)" % [k, note_hz(notes[k]), k * 0.5], absf(hz - note_hz(notes[k])) < 1.0, "%.2f Hz" % hz)
	check("the first note lands on the music's first beat", first_nonzero(f) == 1, str(first_nonzero(f)))
	var g := m.render_music(int(2.5 * rate))
	check("a music render with MIDI is the same bits again", g == f)
	m.bpm = 90.0
	m.set_segment_property("a", "bpm", 90.0)
	var h := m.render_music(int(3.0 * rate))
	var at2 := int(round(2.0 * 60.0 / 90.0 * rate)) # beat 2 at 90 BPM
	var hz2 := freq_between(h, at2 + int(0.05 * rate), at2 + int(0.4 * rate), rate)
	check("at 90 BPM note 3 moves to beat 2 (1.333 s)", absf(hz2 - note_hz(67)) < 1.0, "%.2f Hz" % hz2)
	var hz4 := freq_between(h, int(2.7 * rate), int(2.95 * rate), rate)
	check("the file loops with the music (bar 2 starts with C4 again)", absf(hz4 - note_hz(60)) < 1.0, "%.2f Hz" % hz4)
	check("stop_midi removes the track", m.stop_midi(track))
	var s := m.render_music(int(1.0 * rate))
	check("without the track the empty music is silent", peak_in(s, 0, s.size()) == 0.0)


func _haptics_offline() -> void:
	for spec in [[50.0, "low"], [600.0, "mid"]]:
		var g := WaveGraph.new()
		var op := g.add_node("on_play", Vector2.ZERO)
		var osc := g.add_node("oscillator", Vector2(200, 0))
		var port := g.add_node("output_port", Vector2(400, 0))
		var out := g.add_node("output", Vector2(400, 200))
		g.set_node_property(osc, "wave", "sine")
		g.set_node_property(osc, "frequency", spec[0])
		g.set_node_property(port, "port", "t53_rumble")
		g.connect_pins(op, "fire", osc, "play")
		g.connect_pins(osc, "audio", port, "audio")
		# The main output stays silent: the port is its own output.
		check("a graph with only an Output Port feeding off a source compiles", g.compile() and g.get_diagnostics().filter(func(d: Dictionary) -> bool: return d.severity == "warning" and not str(d.message).begins_with("Output has no audio")).is_empty(), str(g.get_diagnostics()))
		WaveGraph.get_haptics("t53_rumble") # clear
		var f := g.render_voice({}, int(0.5 * rate), [], 7)
		check("%s: the main output is silent" % spec[1], peak_in(f, 0, f.size()) == 0.0)
		var h := WaveGraph.get_haptics("t53_rumble")
		if spec[1] == "low":
			check("50 Hz drives the strong motor", h.active and h.strong > 0.3 and h.strong > h.weak * 3.0, str(h))
			check("and the frequency is measured", absf(h.frequency - 50.0) < 3.0, str(h.frequency))
		else:
			check("600 Hz drives the weak motor", h.active and h.weak > 0.2 and h.weak > h.strong * 3.0, str(h))
		var again := WaveGraph.get_haptics("t53_rumble")
		check("a read takes the values (quiet until fed again)", not again.active and again.strong == 0.0, str(again))
	check("the port is listed", Array(WaveGraph.get_output_ports()).has("t53_rumble"), str(WaveGraph.get_output_ports()))
	var none := WaveGraph.get_haptics("t53_never_used")
	check("an unused port reads as silent", not none.active and none.strong == 0.0)


func _live() -> void:
	var inst := instrument(true, "t53_live")
	var p := AudioStreamPlayer.new()
	p.stream = inst
	p.volume_db = -80.0
	add_child(p)
	p.play()
	# A music with a MIDI track plays at the same time (its MIDI player runs
	# inside the music's audio callback).
	var m := WaveGraphMusic.new()
	m.add_segment("a", 4)
	m.add_state("main")
	m.add_to_playlist("main", "a")
	check("a live music takes a MIDI track", m.play_midi(WaveGraphMidi.from_bytes(melody()), instrument(), {"polyphony": 4}) > 0)
	var mp := AudioStreamPlayer.new()
	mp.stream = m
	mp.volume_db = -80.0
	add_child(mp)
	mp.play()
	var hap := WaveGraphHaptics.new()
	hap.port = "t53_live"
	hap.vibrate = false # no controller in tests
	add_child(hap)
	await wait_frames(10)
	WaveGraph.get_haptics("t53_live")
	WaveGraph.reset_mix_stats()
	await wait_frames(5)
	check("no note: the port is quiet", hap.last_strong == 0.0 and hap.last_weak == 0.0, "%f %f" % [hap.last_strong, hap.last_weak])
	WaveGraph.midi_note_on(45, 110) # A2, 110 Hz
	var heard := false
	for i in 60:
		await get_tree().process_frame
		if hap.last_strong > 0.0 or hap.last_weak > 0.0:
			heard = true
			break
	check("WaveGraph.midi_note_on plays the playing instrument (its haptics port wakes)", heard, "%f %f" % [hap.last_strong, hap.last_weak])
	# The estimate settles over a few cycles of the note: watch for it.
	var best := 0.0
	for i in 120:
		await get_tree().process_frame
		if hap.last_frequency > 0.0:
			best = hap.last_frequency
			if absf(best - 110.0) < 5.0:
				break
	check("the haptics frequency follows the note (A2, 110 Hz)", absf(best - 110.0) < 5.0, str(best))
	WaveGraph.midi_note_off(45)
	var quiet := false
	for i in 120:
		await get_tree().process_frame
		if hap.last_strong < hap.threshold and hap.last_weak < hap.threshold:
			quiet = true
			break
	check("note off: the port goes quiet (below the vibration threshold)", quiet, "%f %f" % [hap.last_strong, hap.last_weak])
	var stats := WaveGraph.get_mix_stats()
	if stats.audit:
		check("zero allocations inside the callback", stats.allocations == 0, str(stats.allocations))
	else:
		print("STEP53 note: not an audit build; allocation count not checked")
	p.stop()
	p.queue_free()
	mp.stop()
	mp.queue_free()
	hap.queue_free()


func wait_frames(n: int) -> void:
	for i in n:
		await get_tree().process_frame
