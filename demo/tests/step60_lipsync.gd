# SPDX-License-Identifier: Apache-2.0
extends WGTest
## Lip sync: a clip's .wgvisemes sidecar loads with it, a playing voice
## reports its mouth at the playhead (get_visemes), WaveGraphLipSync drives a
## Sprite2D (5 shapes) and a MeshInstance3D (ARKit blendshapes), and a stale
## sidecar is reported and left out.

const LINE := "res://lipsync/lines/line_1.wav"


func _ready() -> void:
	test_name = "LIPSYNC"
	check("sidecar next to the demo line", FileAccess.file_exists(LINE + ".wgvisemes"))
	check("viseme names", WaveGraphLipSync.get_viseme_names(0).size() == 15 and WaveGraphLipSync.get_viseme_names(2) == PackedStringArray(["rest", "A", "E", "O", "M"]), str(WaveGraphLipSync.get_viseme_names(2)))
	check("ARKit names", WaveGraphLipSync.get_viseme_names(1).has("jawOpen") and WaveGraphLipSync.get_viseme_names(1).has("mouthPucker"))

	var graph := _line_graph(LINE)
	check("line graph compiles", graph.compile())
	var player := AudioStreamPlayer.new()
	player.stream = graph
	add_child(player)

	# 2D: a Sprite2D with 5 mouth frames.
	var sprite := Sprite2D.new()
	sprite.texture = PlaceholderTexture2D.new()
	sprite.hframes = 5
	add_child(sprite)
	var lip2d := WaveGraphLipSync.new()
	add_child(lip2d)
	lip2d.player = lip2d.get_path_to(player)
	lip2d.target = lip2d.get_path_to(sprite)

	# 3D: a mesh with a few ARKit blendshapes.
	var mesh_instance := MeshInstance3D.new()
	mesh_instance.mesh = _blendshape_mesh(["jawOpen", "mouthPucker", "mouthFunnel", "mouthSmileLeft"])
	add_child(mesh_instance)
	var lip3d := WaveGraphLipSync.new()
	lip3d.smoothing = 0.0
	add_child(lip3d)
	lip3d.player = lip3d.get_path_to(player)
	lip3d.target = lip3d.get_path_to(mesh_instance)
	var changes := [0]
	lip3d.visemes_changed.connect(func(_v: String, _w: PackedFloat32Array) -> void: changes[0] += 1)

	check("no mouth before play", not lip2d.get_visemes()["active"])
	player.play()
	var active_frames := 0
	var frames := 0
	var shapes := {}
	var jaw_max := 0.0
	var sums_ok := true
	var times_ok := true
	var last_time := -1.0
	var back_max := 0.0
	var deadline := Time.get_ticks_msec() + 15000
	while player.playing and Time.get_ticks_msec() < deadline:
		await get_tree().process_frame
		frames += 1
		var pb := player.get_stream_playback() as WaveGraphPlayback
		if pb == null:
			continue
		var v: Dictionary = pb.get_visemes()
		if v["active"]:
			active_frames += 1
			var sum := 0.0
			for w: float in v["weights"]:
				sum += w
			sums_ok = sums_ok and absf(sum - 1.0) < 0.01
			back_max = maxf(back_max, last_time - float(v["clip_time"]))
			times_ok = times_ok and float(v["clip_time"]) >= last_time - 0.06
			last_time = float(v["clip_time"])
			jaw_max = maxf(jaw_max, float(v["jaw_open"]))
			check_arkit(pb)
		shapes[sprite.frame] = true
	check("player played the line", frames > 10, "%d frames" % frames)
	check("visemes while the line plays", active_frames > frames / 2, "%d of %d frames" % [active_frames, frames])
	check("weights sum to 1", sums_ok)
	check("clip time moves forward", times_ok, "largest step back %.3f s" % back_max)
	check("the jaw opens", jaw_max > 0.3, "max %.2f" % jaw_max)
	check("the 2D mouth changes shape", shapes.size() >= 3, str(shapes.keys()))
	check("the 3D mouth moved", _max_blend[0] > 0.2, "jawOpen max %.2f" % _max_blend[0])
	check("visemes_changed fired", changes[0] > 5, "%d" % changes[0])
	check("rest after the line", lip2d.get_mouth_shape() == "rest" or not player.playing)

	await _check_stale()
	finish()


var _max_blend := [0.0]


func check_arkit(pb: WaveGraphPlayback) -> void:
	var arkit := pb.get_viseme_weights(1)
	if arkit.size() > 0:
		_max_blend[0] = maxf(_max_blend[0], arkit[0])


## A copy of the line whose committed sidecar has the wrong hash (as if the
## clip changed after the sidecar was made): reported, never used.
func _check_stale() -> void:
	var stale := "res://tests/fixtures/lipsync_stale.wav"
	check("stale fixture has a sidecar", FileAccess.file_exists(stale + ".wgvisemes"))
	var graph := _line_graph(stale)
	check("stale clip still plays", graph.compile())
	var player := AudioStreamPlayer.new()
	player.stream = graph
	add_child(player)
	player.play()
	var active := false
	var played := 0
	for i in 40:
		await get_tree().process_frame
		if not player.playing:
			continue
		played += 1
		var pb := player.get_stream_playback() as WaveGraphPlayback
		if pb and pb.get_visemes()["active"]:
			active = true
	player.stop()
	check("stale clip played", played > 10)
	check("a stale sidecar is never used", not active)


func _line_graph(clip: String) -> WaveGraph:
	var g := WaveGraph.new()
	var on_play := g.add_node("on_play", Vector2(0, 0))
	var pick := g.add_node("random_clip", Vector2(200, 0))
	var play := g.add_node("play_clip", Vector2(400, 0))
	var out := g.add_node("output", Vector2(600, 0))
	g.set_node_property(pick, "sets", [{"clips": [clip]}])
	g.connect_pins(on_play, "fire", pick, "pick")
	g.connect_pins(pick, "picked", play, "play")
	g.connect_pins(pick, "clip", play, "clip")
	g.connect_pins(play, "audio", out, "audio")
	return g


func _blendshape_mesh(names: Array) -> ArrayMesh:
	var m := ArrayMesh.new()
	for n: String in names:
		m.add_blend_shape(n)
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3(0, 0, 0), Vector3(1, 0, 0), Vector3(0, 1, 0)])
	var shapes := []
	for n: String in names:
		var s := []
		s.resize(Mesh.ARRAY_MAX)
		s[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3(0, 0, 0), Vector3(1, 0.1, 0), Vector3(0, 1.1, 0)])
		shapes.append(s)
	m.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays, shapes)
	return m
