extends WGTest
## The graph document is a stored property: a WaveGraph embedded in a scene
## keeps its nodes when the scene is saved, duplicate() copies them, and a
## reload that replaces the cached resource (copy_from) picks up file changes.


func _ready() -> void:
	test_name = "STEP35"
	_embedded_in_scene()
	_duplicate()
	_reload_replaces_cached()
	_music_embedded_and_duplicated()
	finish()


func _music_embedded_and_duplicated() -> void:
	var m := load("res://examples/music/music.wavemusic") as WaveGraphMusic
	var original := m.to_text()
	var copy := m.duplicate() as WaveGraphMusic
	check("music: duplicate() copies the document", copy.to_text() == original)
	var player := AudioStreamPlayer.new()
	player.name = "Music"
	player.stream = copy
	var scene := PackedScene.new()
	scene.pack(player)
	var path := "user://step35_music.tscn"
	check("music: a scene with embedded music saves", ResourceSaver.save(scene, path) == OK)
	player.free()
	var loaded: PackedScene = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE)
	var inst := loaded.instantiate() as AudioStreamPlayer
	var m2 := inst.stream as WaveGraphMusic
	check("music: the embedded music keeps its segments and states", m2 != null and m2.to_text() == original)
	inst.free()


func _graph() -> WaveGraph:
	var g := WaveGraph.new()
	var on_play := g.add_node("on_play", Vector2.ZERO)
	var osc := g.add_node("oscillator", Vector2(200, 0))
	var out := g.add_node("output", Vector2(400, 0))
	g.connect_pins(on_play, "fire", osc, "play")
	g.connect_pins(osc, "audio", out, "audio")
	g.set_node_property(osc, "frequency", 330.0)
	g.random_seed = 7
	return g


func _embedded_in_scene() -> void:
	var g := _graph()
	var player := AudioStreamPlayer.new()
	player.name = "Player"
	player.stream = g
	var scene := PackedScene.new()
	scene.pack(player)
	var path := "user://step35_embedded.tscn"
	check("a scene with an embedded graph saves", ResourceSaver.save(scene, path) == OK)
	player.free()
	var loaded: PackedScene = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE)
	var inst := loaded.instantiate() as AudioStreamPlayer
	var g2 := inst.stream as WaveGraph
	check("the embedded graph comes back as a WaveGraph", g2 != null)
	if g2:
		check("with all its nodes", g2.get_node_ids().size() == 3, str(g2.get_node_ids()))
		check("and its wires", g2.get_connections().size() == 2, str(g2.get_connections().size()))
		check("and its seed", g2.random_seed == 7)
		check("and it plays", g2.compile() and WGTest.peak(g2.render_voice({}, 4410)) > 0.1)
	inst.free()


func _duplicate() -> void:
	var g := _graph()
	var d := g.duplicate() as WaveGraph
	check("duplicate() copies the document", d.to_text() == g.to_text())
	d.set_node_property(d.get_node_ids()[1], "frequency", 440.0)
	check("and the copy is independent", d.to_text() != g.to_text())


func _reload_replaces_cached() -> void:
	var path := "user://step35_reload.wavegraph"
	var g := _graph()
	check("a graph file saves", ResourceSaver.save(g, path) == OK)
	var cached: WaveGraph = ResourceLoader.load(path)
	var before := cached.get_node_ids().size()
	# Another graph written to the same path, outside the cached instance.
	var other := WaveGraph.new()
	other.add_node("on_play", Vector2.ZERO)
	other.add_node("output", Vector2(200, 0))
	var f := FileAccess.open(path, FileAccess.WRITE)
	f.store_string(other.to_text())
	f.close()
	var reloaded: WaveGraph = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_REPLACE)
	check("a replacing reload updates the cached instance", reloaded == cached and cached.get_node_ids().size() == 2, "before %d, after %d" % [before, cached.get_node_ids().size()])
	check("its text matches the file", cached.to_text() == other.to_text())
