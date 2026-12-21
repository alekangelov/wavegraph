extends WGTest
## Global states, switch groups and global parameters (WaveGraphStates,
## WaveGraph.set_state()), and why voices end or go silent (voice states and
## reasons). A state change lands on an exact frame, fades over the group's
## transition, waits for the music's beat or bar when its rule says so, and a
## music that follows the group changes state through its own transitions.
## Definitions load from JSON text and write back the same bytes.

const LEVEL_A := "res://tests/fixtures/music/level_a.wav" # 4 s of 0.25
const LEVEL_B := "res://tests/fixtures/music/level_b.wav" # 4 s of 0.5
const SINE_440 := "res://tests/fixtures/sine_mono_48k.wav"
const LONG_300 := "res://tests/fixtures/tone_gravel_300hz.wav"

const DEFS := """{
	"format": "wavegraph_states",
	"format_version": 1,
	"groups": [
		{
			"default": "off",
			"fade": 0.0,
			"name": "t48_combat",
			"states": ["off", "on", "boss"],
			"sync": "immediate",
			"transitions": [
				{"fade": 0.1, "from": "*", "sync": "immediate", "to": "boss"}
			]
		},
		{
			"default": "calm",
			"fade": 0.0,
			"name": "t48_mood",
			"states": ["calm", "action"],
			"sync": "immediate",
			"transitions": []
		}
	],
	"parameters": [
		{"default": 0.5, "max": 1.0, "min": 0.0, "name": "t48_intensity", "smoothing": 0.0}
	]
}"""

var rate := 48000.0
var states: Object
var events: Array = []


func _ready() -> void:
	test_name = "STEP48"
	rate = AudioServer.get_mix_rate()
	states = Engine.get_singleton("WaveGraphStates")
	check("WaveGraphStates is an Engine singleton", Engine.has_singleton("WaveGraphStates") and states != null)
	states.state_changed.connect(func(g: String, s: String, p: String) -> void: events.append([g, s, p]))
	_definitions()
	_set_and_signals()
	_exact_frame()
	_fades()
	_parameters()
	_music_follow()
	_voice_reasons()
	await _live()
	finish()


## Global State (group, state) -> Gain of a 220 Hz sine.
func _state_graph(group: String, state: String, output := "weight") -> WaveGraph:
	var g := WaveGraph.new()
	var on_play := g.add_node("on_play", Vector2.ZERO)
	var osc := g.add_node("oscillator", Vector2(200, 0))
	var gs := g.add_node("global_state", Vector2(200, 200))
	var gain := g.add_node("gain", Vector2(400, 0))
	var out := g.add_node("output", Vector2(600, 0))
	g.set_node_property(gs, "group", group)
	g.set_node_property(gs, "state", state)
	g.set_node_property(out, "hold", true) # keep listening for changes
	g.connect_pins(on_play, "fire", osc, "play")
	g.connect_pins(osc, "audio", gain, "audio")
	var e := g.connect_pins(gs, output, gain, "gain")
	check("Global State %s wires into Gain" % output, e == "", e)
	g.connect_pins(gain, "audio", out, "audio")
	return g


static func first_nonzero(f: PackedVector2Array, from := 0) -> int:
	for i in range(from, f.size()):
		if absf(f[i].x) > 1e-7:
			return i
	return -1


static func peak_range(f: PackedVector2Array, a: int, b: int) -> float:
	var p := 0.0
	for i in range(a, mini(b, f.size())):
		p = maxf(p, absf(f[i].x))
	return p


func _definitions() -> void:
	check("definitions load", states.load_definitions_text(DEFS, true) == OK, states.get_load_error())
	check("groups and states are listed", states.get_groups().has("t48_combat") and Array(states.get_group_states("t48_combat")) == ["off", "on", "boss"], str(states.get_group_states("t48_combat")))
	check("a group starts at its default", states.get_state("t48_combat") == "off")
	check("a parameter starts at its default", is_equal_approx(states.get_global_parameter("t48_intensity"), 0.5))
	var text: String = states.get_definitions_text()
	check("definitions write back as deterministic JSON", text.ends_with("\n") and text.contains("\"t48_combat\"") and text.contains("\"fade\": 0.1"), text.substr(0, 200))
	check("the written text loads again to the same text", states.load_definitions_text(text) == OK and states.get_definitions_text() == text)
	check("a malformed file is refused with a reason", states.load_definitions_text("{\"groups\": [{\"name\": \"bad name\"}]}") != OK and states.get_load_error() != "", states.get_load_error())
	check("the refused file changed nothing", states.get_state("t48_combat") == "off")


func _set_and_signals() -> void:
	events.clear()
	check("set_state reports a change", states.set_state("t48_mood", "action"))
	check("get_state reads it back", states.get_state("t48_mood") == "action" and WaveGraph.get_state("t48_mood") == "action")
	check("state_changed(group, state, previous) fires once", events == [["t48_mood", "action", "calm"]], str(events))
	check("setting the same state again is no change", not WaveGraph.set_state("t48_mood", "action") and events.size() == 1)
	check("WaveGraph.set_state is a shortcut", WaveGraph.set_state("t48_mood", "calm") and states.get_state("t48_mood") == "calm")
	check("a group made on the fly works without a file", WaveGraph.set_state("t48_surface", "gravel") and WaveGraph.get_state("t48_surface") == "gravel")
	var snap: Dictionary = states.get_snapshot()
	check("the snapshot has groups and parameters", snap.groups.has("t48_surface") and snap.groups.t48_surface.state == "gravel" and snap.parameters.has("t48_intensity"), str(snap.groups.get("t48_surface")))
	check("an unknown group reads as no state", WaveGraph.get_state("t48_nope") == "")
	# Live Link (what Studio's States tab sends): the same as set_state, signals included.
	events.clear()
	var r := WaveGraph.live_request({"op": "set_state", "group": "t48_mood", "state": "action"})
	check("Live Link set_state sets the game's state", r.ok and r.changed and WaveGraph.get_state("t48_mood") == "action" and events == [["t48_mood", "action", "calm"]], str(r))
	r = WaveGraph.live_request({"op": "set_global_parameter", "name": "t48_intensity", "value": 0.75})
	check("Live Link set_global_parameter", r.ok and is_equal_approx(WaveGraph.get_global_parameter("t48_intensity"), 0.75), str(r))
	r = WaveGraph.live_request({"op": "states"})
	check("Live Link states: values and definitions", r.ok and r.states.groups.t48_mood.state == "action" and String(r.definitions).contains("t48_combat"))
	r = WaveGraph.live_request({"op": "stats", "graph_voices": false})
	check("Live Link stats carry the states", r.ok and r.stats.has("states") and r.stats.states.groups.has("t48_mood"))
	WaveGraph.set_state("t48_mood", "calm")
	WaveGraph.set_global_parameter("t48_intensity", 0.5)


func _exact_frame() -> void:
	states.set_state("t48_combat", "off")
	var g := _state_graph("t48_combat", "on")
	var at := 1000 # not on a callback boundary
	var out := g.render_voice({}, 4096, [{"frame": at, "state": "t48_combat", "value": "on"}], 1)
	check("off: the graph is silent before the change", peak_range(out, 0, at) == 0.0, "%.6f" % peak_range(out, 0, at))
	var first := first_nonzero(out)
	check("the change lands on its exact frame", first >= at and first <= at + 1, "first sound at %d, change at %d" % [first, at])
	check("and stays on after it", peak_range(out, at + 500, 4096) > 0.2)
	check("the render's change set the global state", states.get_state("t48_combat") == "on")
	# A voice started while the group is already in the state hears it at once.
	var on_now := g.render_voice({}, 1024, [], 1)
	check("a voice started in the state plays from its first frames", first_nonzero(on_now) >= 0 and first_nonzero(on_now) < 4)
	# Leaving the state (no fade on this group).
	var off := g.render_voice({}, 4096, [{"frame": 2048, "state": "t48_combat", "value": "off"}], 1)
	# (Gain smooths its own level changes over a few ms, so the drop starts on that frame.)
	var before := peak_range(off, 1800, 2048)
	check("the weight drops from the exact frame the group leaves the state", before > 0.2 and peak_range(off, 2048, 2056) < before and peak_range(off, 2048 + 1024, 4096) == 0.0, "%.3f before, %.3f after" % [before, peak_range(off, 2048, 2056)])


func _fades() -> void:
	states.set_state("t48_combat", "off")
	var g := _state_graph("t48_combat", "boss")
	var at := 2048
	var out := g.render_voice({}, at + int(rate * 0.3), [{"frame": at, "state": "t48_combat", "value": "boss"}], 1)
	var fade := int(rate * 0.1)
	var early := peak_range(out, at, at + fade / 4)
	var late := peak_range(out, at + fade + 256, out.size())
	check("the off -> boss rule fades the weight in over 100 ms", early > 0.0 and early < late * 0.4 and late > 0.4, "first quarter %.3f, after %.3f" % [early, late])
	var mid := peak_range(out, at + fade / 2 - 64, at + fade / 2 + 64)
	check("halfway through the fade it is about half", mid > late * 0.35 and mid < late * 0.65, "%.3f of %.3f" % [mid, late])
	states.set_state("t48_combat", "off")


func _parameters() -> void:
	var g := WaveGraph.new()
	var on_play := g.add_node("on_play", Vector2.ZERO)
	var osc := g.add_node("oscillator", Vector2(200, 0))
	var gp := g.add_node("global_parameter", Vector2(200, 200))
	var gain := g.add_node("gain", Vector2(400, 0))
	var out := g.add_node("output", Vector2(600, 0))
	g.set_node_property(gp, "parameter", "t48_intensity")
	g.connect_pins(on_play, "fire", osc, "play")
	g.connect_pins(osc, "audio", gain, "audio")
	check("Global Parameter wires into Gain", g.connect_pins(gp, "value", gain, "gain") == "")
	g.connect_pins(gain, "audio", out, "audio")
	WaveGraph.set_global_parameter("t48_intensity", 0.25)
	var quiet := g.render_voice({}, 4096, [], 1)
	var full := g.render_voice({}, 4096, [{"frame": 1000, "global": "t48_intensity", "value": 1.0}], 1)
	var a := peak_range(quiet, 1024, 4096)
	var b := peak_range(full, 2048, 4096)
	check("the parameter scales every voice", a > 0.0 and absf(b / a - 4.0) < 0.05, "%.4f vs %.4f" % [a, b])
	check("a parameter change lands on its exact frame", peak_range(full, 0, 1000) <= a * 1.001 and peak_range(full, 1000, 1200) > a * 1.5)
	WaveGraph.set_global_parameter("t48_intensity", 9.0)
	check("values are clamped to the defined range", is_equal_approx(WaveGraph.get_global_parameter("t48_intensity"), 1.0))
	WaveGraph.set_global_parameter("t48_intensity", 0.5)


func _music_follow() -> void:
	var m := WaveGraphMusic.new()
	m.add_segment("a", 2)
	m.add_stem("a", "main", LEVEL_A)
	m.add_segment("b", 2)
	m.add_stem("b", "main", LEVEL_B)
	m.add_state("calm")
	m.add_to_playlist("calm", "a")
	m.add_state("action")
	m.add_to_playlist("action", "b")
	m.follow_group = "t48_mood"
	check("follow_group is stored in the document", m.to_text().contains("\"follow_group\": \"t48_mood\""))
	WaveGraph.set_state("t48_mood", "action")
	m.render_music(64)
	var start := m.poll().filter(func(e: Dictionary) -> bool: return e.type == "segment_started")
	check("a following music starts in the group's state", start.size() >= 1 and start[0].segment == "b", str(start))
	WaveGraph.set_state("t48_mood", "calm")
	var spb := int(rate / 2.0)
	m.render_music(int(rate * 3.0), [{"frame": int(rate * 1.3), "global_state": "t48_mood", "value": "action"}])
	var sc := m.poll().filter(func(e: Dictionary) -> bool: return e.type == "state_changed" and e.to == "action")
	check("a global change goes through the music's own rule (next bar)", sc.size() == 1 and sc[0].frame == 4 * spb, str(sc))
	WaveGraph.set_state("t48_mood", "calm")


func _voice_reasons() -> void:
	var mixer := WaveGraphMixer.get_singleton()
	mixer.set_category("t48_one", {"max_voices": 1, "steal": "oldest"})
	var g := _clip_graph(SINE_440, "t48_one")
	var a := g.instantiate_playback()
	var b := g.instantiate_playback()
	a.start(0.0)
	a.mix_audio(1.0, 512)
	b.start(0.0)
	for i in 10:
		a.mix_audio(1.0, 512)
	var trace := g.get_voice_trace()
	check("a stolen voice says stolen, by which policy", trace.size() >= 1 and trace[0].state == "stolen" and trace[0].reason == "limit_oldest" and trace[0].category == "t48_one", str(trace[0] if trace.size() > 0 else {}))
	b.stop()
	trace = g.get_voice_trace()
	check("a stopped voice says stopped", trace[1].state == "stopped" and trace[1].reason == "")

	mixer.set_category("t48_refuse", {"max_voices": 1, "steal": "refuse_new"})
	var r := _clip_graph(SINE_440, "t48_refuse")
	var r1 := r.instantiate_playback()
	var r2 := r.instantiate_playback()
	r1.start(0.0)
	r2.start(0.0)
	trace = r.get_voice_trace()
	check("a refused voice says refused: category full", trace.size() == 2 and trace[1].state == "refused" and trace[1].reason == "category_full", str(trace[1] if trace.size() > 1 else {}))
	r1.stop()

	mixer.set_category("t48_prio", {"max_voices": 1, "steal": "lowest_priority"})
	var hi := _clip_graph(SINE_440, "t48_prio", 9)
	var lo := _clip_graph(SINE_440, "t48_prio", 1)
	var h := hi.instantiate_playback()
	var l := lo.instantiate_playback()
	h.start(0.0)
	l.start(0.0)
	trace = lo.get_voice_trace()
	check("a voice outranked by every playing voice says so", trace.size() == 1 and trace[0].state == "refused" and trace[0].reason == "outranked" and trace[0].priority == 1, str(trace))
	h.stop()

	var v := _clip_graph(LONG_300)
	v.virtualize = true
	var pb := v.instantiate_playback()
	pb.start(0.0)
	pb.mix_audio(1.0, 512)
	pb.set_audibility(0.0)
	for i in 20:
		pb.mix_audio(1.0, 512)
	trace = v.get_voice_trace()
	var t: Dictionary = trace[trace.size() - 1]
	check("a virtual voice says virtual: inaudible", t.state == "virtual" and t.reason == "inaudible" and t.virtual, str(t))
	check("with the time it spent virtual", absf(t.virtual_seconds - 512.0 * 20.0 / rate) < 0.002 and t.virtual_entries == 1, "%.4f s, %d" % [t.virtual_seconds, t.virtual_entries])
	check("and how far below the threshold it was", t.audibility_db < t.threshold_db, "%.1f dB vs %.1f dB" % [t.audibility_db, t.threshold_db])
	pb.set_audibility(1.0)
	pb.mix_audio(1.0, 512)
	trace = v.get_voice_trace()
	t = trace[trace.size() - 1]
	check("back to playing when audible, keeping its virtual time", t.state == "playing" and t.virtual_seconds > 0.2)
	pb.stop()
	mixer.reset()


static func _clip_graph(path: String, category := "", priority := 0) -> WaveGraph:
	var g := WaveGraph.new()
	var on_play := g.add_node("on_play", Vector2.ZERO)
	var pick := g.add_node("random_clip", Vector2(200, 0))
	var play := g.add_node("play_clip", Vector2(400, 0))
	var out := g.add_node("output", Vector2(600, 0))
	g.set_node_property(pick, "sets", [{"clips": [path]}])
	g.connect_pins(on_play, "fire", pick, "pick")
	g.connect_pins(pick, "clip", play, "clip")
	g.connect_pins(pick, "picked", play, "play")
	g.connect_pins(play, "audio", out, "audio")
	g.category = category
	g.priority = priority
	g.random_seed = 7
	return g


## Real players: changes made while voices play reach them through the audio
## thread with no allocation (audit builds count them), and a following music
## changes state.
func _live() -> void:
	var g := _state_graph("t48_combat", "on")
	var players: Array[AudioStreamPlayer] = []
	for i in 3:
		var p := AudioStreamPlayer.new()
		p.stream = g
		p.volume_db = -60.0
		add_child(p)
		players.append(p)
		p.play()
	await wait_seconds(0.2)
	WaveGraph.reset_mix_stats()
	var flips := 0
	var end := Time.get_ticks_msec() + 1000
	while Time.get_ticks_msec() < end:
		await get_tree().process_frame
		flips += 1
		WaveGraph.set_state("t48_combat", "on" if flips % 2 == 0 else "boss")
		WaveGraph.set_global_parameter("t48_intensity", float(flips % 10) / 10.0)
	var stats := WaveGraph.get_mix_stats()
	check("voices mixed while the state flipped every frame", stats.calls > 0 and flips > 10, "%d callbacks, %d flips" % [stats.calls, flips])
	if stats.audit:
		check("zero allocations inside the callback", stats.allocations == 0, str(stats.allocations))
	else:
		print("STEP48 note: not an audit build; allocation count not checked")
	for p in players:
		p.stop()
		p.queue_free()
	WaveGraph.set_state("t48_combat", "off")
