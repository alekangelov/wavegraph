# SPDX-License-Identifier: Apache-2.0
extends WGTest
## Lite voices, VCAs, allocation stats and occlusion for posted sounds.
## Lite voices: a clip player (Random Clip, Random pitch, Gain, Pan, Filter)
## and a layered one-shot (Trigger Delay, Chance, Mix, Delay, Reverb) render
## the same bits on the lite path as on the full graph path, through players
## and through WaveGraphServer, and the server reports them.
## VCAs scale a category's voices and a bus, snapshots blend VCA levels,
## mute silences, the mix settings file carries them. Allocation stats are
## reported per memory tag with budgets. A sound posted on a node behind a
## wall in a room scene gets occlusion from WaveGraphAcoustics' ray budget,
## and the occlusion lowers its audibility (an occluded voice goes virtual).

const CLIP := "res://tests/fixtures/sine_stereo_48k.wav"
const CLIP2 := "res://tests/fixtures/sine_mono_48k.wav"

var rate := 48000.0
var mixer: Object


func _ready() -> void:
	test_name = "STEP52"
	rate = AudioServer.get_mix_rate()
	mixer = WaveGraphMixer.get_singleton()
	WaveGraphServer.set_output_enabled(false)
	WaveGraphServer.set_auto_update(false)
	_lite()
	_lite_server()
	_vca()
	_vca_snapshots()
	_vca_settings_file()
	_allocations()
	await _occlusion()
	mixer.reset()
	finish()


## nodes: [type, props]; wires: [from, pin, to, pin].
func _make(nodes: Array, wires: Array) -> WaveGraph:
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
	g.compile()
	return g


## Random Clip of two clips, a random pitch, Gain, Pan and a Filter.
func _footstep(pitched := true) -> WaveGraph:
	return _make([
			["on_play", {}],
			["random_clip", {"sets": [{"clips": [CLIP, CLIP2]}]}],
			["random", {"min": -3.0 if pitched else 0.0, "max": 3.0 if pitched else 0.0}],
			["play_clip", {}],
			["gain", {"gain": 0.6}],
			["pan", {"pan": 0.4}],
			["filter", {"mode": "lowpass", "cutoff": 3000.0}],
			["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "trigger"], [1, "picked", 3, "play"], [1, "clip", 3, "clip"],
		[2, "value", 3, "pitch"], [3, "audio", 4, "audio"], [4, "audio", 5, "audio"], [5, "audio", 6, "audio"],
		[6, "audio", 7, "audio"], [3, "ended", 7, "finish"]])


func _render_seeded(g: WaveGraph, seed: int, frames: int) -> PackedVector2Array:
	g.set_random_seed(seed)
	var out := PackedVector2Array()
	for i in 3: # three voices one after another share the graph's random state
		out.append_array(render(g, frames))
	return out


func _lite() -> void:
	var g := _footstep()
	var info: Dictionary = mixer.get_graph_lite_info(g)
	check("a footstep graph is lite", bool(info.lite), str(info))
	# A clip's audio read by two nodes keeps the full path, and says why.
	var split := _make([["on_play", {}], ["random_clip", {"sets": [{"clips": [CLIP]}]}], ["play_clip", {}], ["delay", {}], ["mix", {}], ["output", {}]],
		[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"], [2, "audio", 4, "a"],
		[3, "audio", 4, "b"], [4, "audio", 5, "audio"]])
	info = mixer.get_graph_lite_info(split)
	check("a clip feeding two nodes isn't lite, and says why", not bool(info.lite) and String(info.reason).contains("more than one node"), str(info))
	check("lite voices are on by default", mixer.get_lite_voices_enabled())
	var layered := _layered()
	info = mixer.get_graph_lite_info(layered)
	check("a layered one-shot (Trigger Delay, Chance, Mix, Delay, Reverb) is lite", bool(info.lite), str(info))
	var graphs := {"pitched": _footstep(true), "unpitched": _footstep(false), "layered": layered}
	for name in graphs:
		var gg: WaveGraph = graphs[name]
		var a := _render_seeded(gg, 7, int(rate * 0.6))
		mixer.set_lite_voices_enabled(false)
		var b := _render_seeded(gg, 7, int(rate * 0.6))
		mixer.set_lite_voices_enabled(true)
		check("lite == full path, bit for bit (%s)" % name, a == b and peak(a) > 0.05, "peak %.3f, sizes %d/%d" % [peak(a), a.size(), b.size()])


## Layered one-shot: two picked layers (one late, through Trigger Delay; a
## third by Chance), random gains, summed by a Mix, then a Delay and a Reverb
## (those two on their own kernels inside the lite voice).
func _layered() -> WaveGraph:
	return _make([
			["on_play", {}], # 0
			["random_clip", {"sets": [{"clips": [CLIP, CLIP2]}]}], # 1
			["random", {"min": -2.0, "max": 2.0}], # 2
			["play_clip", {}], # 3
			["random", {"min": 0.4, "max": 0.9}], # 4
			["gain", {}], # 5
			["trigger_delay", {"time": 30.0}], # 6
			["random_clip", {"sets": [{"clips": [CLIP2, CLIP]}]}], # 7
			["play_clip", {}], # 8
			["chance", {"probability": 0.5}], # 9
			["random_clip", {"sets": [{"clips": [CLIP]}]}], # 10
			["play_clip", {}], # 11
			["mix", {"gain_b": 0.5, "gain_c": 0.7}], # 12
			["delay", {"time": 40.0, "mix": 0.3}], # 13
			["reverb", {"mix": 0.2}], # 14
			["output", {}]], # 15
		[[0, "fire", 1, "pick"], [0, "fire", 2, "trigger"], [0, "fire", 4, "trigger"], [1, "picked", 3, "play"], [1, "clip", 3, "clip"],
		[2, "value", 3, "pitch"], [3, "audio", 5, "audio"], [4, "value", 5, "gain"],
		[0, "fire", 6, "trigger"], [6, "fire", 7, "pick"], [7, "picked", 8, "play"], [7, "clip", 8, "clip"],
		[0, "fire", 9, "trigger"], [9, "passed", 10, "pick"], [10, "picked", 11, "play"], [10, "clip", 11, "clip"],
		[5, "audio", 12, "a"], [8, "audio", 12, "b"], [11, "audio", 12, "c"],
		[12, "audio", 13, "audio"], [13, "audio", 14, "audio"], [14, "audio", 15, "audio"]])


func _node3d(pos: Vector3) -> Node3D:
	var n := Node3D.new()
	add_child(n)
	n.global_position = pos
	return n


func _lite_server() -> void:
	var listener := _node3d(Vector3.ZERO)
	WaveGraphServer.set_listener(listener)
	var g := _footstep()
	var nodes: Array[Node3D] = []
	for i in 200:
		var n := _node3d(Vector3(randf_range(-20, 20), 0, randf_range(-20, 20)))
		nodes.append(n)
		WaveGraphServer.post(g, n)
	WaveGraphServer.update(0.0)
	WaveGraphServer.mix(512)
	var st: Dictionary = WaveGraphServer.get_stats()
	check("posted footsteps run as lite voices", int(st.get("lite_voices", -1)) == 200, str(st.get("lite_voices")))
	# The same scene twice: same bits (lite and full alike).
	var runs: Array = []
	for lite in [true, false]:
		mixer.set_lite_voices_enabled(lite)
		g.set_random_seed(11)
		for n in nodes:
			WaveGraphServer.stop_all(n)
		WaveGraphServer.mix(512)
		WaveGraphServer.update(0.0)
		for n in nodes:
			WaveGraphServer.post(g, n)
		WaveGraphServer.update(0.0)
		var out := PackedVector2Array()
		for k in 20:
			out.append_array(WaveGraphServer.mix(512))
		runs.append(out)
	mixer.set_lite_voices_enabled(true)
	check("the server's bus mix is the same on both paths", runs[0] == runs[1] and peak(runs[0]) > 0.01, "peak %.3f" % peak(runs[0]))
	for n in nodes:
		WaveGraphServer.stop_all(n)
		n.queue_free()
	WaveGraphServer.mix(512)
	WaveGraphServer.update(0.0)
	listener.queue_free()


func _tone_graph(category: String) -> WaveGraph:
	var g := _make([["on_play", {}], ["oscillator", {"frequency": 220.0, "level": 0.5}], ["output", {"hold": true}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "audio"]])
	g.set_category(category)
	return g


func _level(g: WaveGraph) -> float:
	var f := render(g, int(rate * 0.2))
	return peak(f.slice(f.size() - 2048))


func _bus(name: String) -> int:
	var idx := AudioServer.get_bus_index(name)
	if idx < 0:
		AudioServer.add_bus()
		idx = AudioServer.bus_count - 1
		AudioServer.set_bus_name(idx, name)
	return idx


func _vca() -> void:
	mixer.set_category("t52_steps", {})
	var g := _tone_graph("t52_steps")
	var ref := _level(g)
	var bus := _bus("T52Bus")
	AudioServer.set_bus_volume_db(bus, -3.0)
	mixer.set_vca("T52", {"categories": ["t52_steps"], "buses": ["T52Bus"], "volume_db": -6.0})
	mixer.update(0.016)
	check("the VCA is listed", mixer.get_vca_names().has("T52") and float(mixer.get_vca("T52").volume_db) == -6.0, str(mixer.get_vca("T52")))
	var lv := _level(g)
	check("a -6 dB VCA scales its category's voices", absf(lv / ref - 0.50119) < 0.002, "%.4f / %.4f" % [lv, ref])
	check("and adds -6 dB to its bus (on the bus's own -3)", absf(AudioServer.get_bus_volume_db(bus) + 9.0) < 0.01, "%.2f" % AudioServer.get_bus_volume_db(bus))
	mixer.set_vca_volume_db("T52", -12.0, 100.0)
	mixer.update(0.05)
	var mid: float = mixer.get_vca_volume_db("T52")
	check("a VCA level fades", mid < -6.5 and mid > -11.5, "%.2f" % mid)
	mixer.update(0.1)
	check("and arrives", absf(mixer.get_vca_volume_db("T52") + 12.0) < 0.01, "%.2f" % mixer.get_vca_volume_db("T52"))
	mixer.set_vca_mute("T52", true)
	mixer.update(0.016)
	check("a muted VCA silences its category", _level(g) == 0.0)
	check("and mutes its bus", AudioServer.is_bus_mute(bus))
	mixer.set_vca_mute("T52", false)
	mixer.remove_vca("T52")
	mixer.update(0.016)
	check("removing it restores the voices", absf(_level(g) - ref) < 1e-5)
	check("and the bus", absf(AudioServer.get_bus_volume_db(bus) + 3.0) < 0.01, "%.2f" % AudioServer.get_bus_volume_db(bus))


func _vca_snapshots() -> void:
	var g := _tone_graph("t52_steps")
	var ref := _level(g)
	mixer.set_vca("T52", {"categories": ["t52_steps"], "volume_db": 0.0})
	var snap := WaveGraphMixSnapshot.new()
	snap.set_vca_volume_db("T52", -20.0)
	check("a snapshot names its VCAs", snap.get_vca_names() == PackedStringArray(["T52"]))
	mixer.push_snapshot(snap, 0.0)
	mixer.update(0.016)
	check("a snapshot sets the VCA level", absf(mixer.get_vca_volume_db("T52") + 20.0) < 0.01, "%.2f" % mixer.get_vca_volume_db("T52"))
	check("and the voices follow", absf(_level(g) / ref - 0.1) < 0.001)
	mixer.set_snapshot_weight(snap, 0.5)
	mixer.update(0.016)
	check("half a snapshot blends halfway", absf(mixer.get_vca_volume_db("T52") + 10.0) < 0.05, "%.2f" % mixer.get_vca_volume_db("T52"))
	mixer.pop_snapshot(snap, 0.0)
	mixer.update(0.016)
	check("popping it restores the VCA's own level", absf(mixer.get_vca_volume_db("T52")) < 0.01, "%.2f" % mixer.get_vca_volume_db("T52"))
	mixer.remove_vca("T52")
	mixer.update(0.016)


func _vca_settings_file() -> void:
	var s := WaveGraphMixSettings.new()
	s.vcas = {"Music": {"buses": PackedStringArray(["Master"]), "categories": PackedStringArray(["t52_music"]), "volume_db": -4.0}}
	var path := "user://t52_mix.tres"
	check("settings with VCAs save", ResourceSaver.save(s, path) == OK)
	var back: WaveGraphMixSettings = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE)
	check("and load back", back != null and back.vcas.has("Music") and float(back.vcas["Music"]["volume_db"]) == -4.0, str(back.vcas if back else null))
	mixer.apply_settings(back)
	check("apply_settings makes the file's VCAs", mixer.get_vca_names() == PackedStringArray(["Music"]) and absf(float(mixer.get_vca("Music").volume_db) + 4.0) < 1e-4)
	mixer.remove_vca("Music")
	mixer.update(0.016)
	DirAccess.remove_absolute(ProjectSettings.globalize_path(path))


func _allocations() -> void:
	var a: Dictionary = mixer.get_allocation_stats()
	for tag in ["general", "graphs", "voices", "clips", "banks", "streaming", "mixing", "music", "dialogue"]:
		if not check("allocation stats have the %s tag" % tag, a.has(tag) and (a[tag] as Dictionary).has("peak"), str(a.keys())):
			return
	check("graphs and voices hold memory", int(a.graphs.bytes) > 0 and int(a.voices.allocations) > 0, "%s %s" % [a.graphs, a.voices])
	mixer.set_allocation_budget("graphs", 1)
	_footstep()
	a = mixer.get_allocation_stats()
	check("going over a budget is reported", int(a.graphs.over_budget) > 0 and int(a.graphs.budget) == 1, str(a.graphs))
	mixer.set_allocation_budget("graphs", 0)


## A wall between the listener and a posted sound, in a room scene: the
## acoustics scheduler casts the server object's occlusion rays from its
## budget, the object's _wg_occlusion follows, and the voice mixer's
## audibility counts it (with virtualize on, the occluded voice goes virtual).
func _occlusion() -> void:
	var room := WaveGraphRoom.new()
	add_child(room)
	var listener := _node3d(Vector3.ZERO)
	WaveGraphServer.set_listener(listener)
	var wall := StaticBody3D.new()
	var shape := CollisionShape3D.new()
	var box := BoxShape3D.new()
	box.size = Vector3(20, 10, 0.5)
	shape.shape = box
	wall.add_child(shape)
	add_child(wall)
	wall.global_position = Vector3(0, 0, -5)
	var behind := _node3d(Vector3(0, 0, -6))
	var clear := _node3d(Vector3(0, 0, 6))
	var g := _tone_graph("")
	g.set_virtualize(true)
	var prev_threshold: float = mixer.get_virtual_threshold_db()
	mixer.set_virtual_threshold_db(-8.0) # 6 m away (unit size 10): +3 dB; occluded: -15 dB
	var hb := WaveGraphServer.post(g, behind)
	var hc := WaveGraphServer.post(g, clear)
	await get_tree().physics_frame
	await get_tree().physics_frame
	var ac := WaveGraphAcoustics.get_server(self)
	check("a room scene has the acoustics scheduler", ac != null)
	if ac == null:
		return
	for i in 4:
		ac.step()
		WaveGraphServer.update(0.016)
		WaveGraphServer.mix(512)
	var occ_b: float = ac.get_server_occlusion(behind)
	var occ_c: float = ac.get_server_occlusion(clear)
	check("the sound behind the wall is occluded", occ_b > 0.99, "%.3f" % occ_b)
	check("the one in the open isn't", occ_c < 0.01, "%.3f" % occ_c)
	check("the rays came from the budget", ac.server_rays_last_frame >= 0 and ac.server_objects_last_frame == 2, "%d rays, %d objects" % [ac.server_rays_last_frame, ac.server_objects_last_frame])
	WaveGraphServer.mix(512)
	var virt := {}
	for o in WaveGraphServer.get_emitters():
		for snd in o.sounds:
			virt[int(snd.handle)] = bool(snd.get("virtual", false))
	check("occlusion lowers audibility: the occluded voice is virtual", virt.get(hb, false) and not virt.get(hc, true), str(virt))
	mixer.set_virtual_threshold_db(prev_threshold)
	WaveGraphServer.stop_everything()
	WaveGraphServer.mix(512)
	WaveGraphServer.update(0.0)
	for n in [room, listener, wall, behind, clear]:
		n.queue_free()
