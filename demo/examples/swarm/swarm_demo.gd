extends Node3D
## Swarm: hundreds of buzzing objects, each with its own sound, and not one
## AudioStreamPlayer per sound. Every orb posts a graph on itself with
## WaveGraphServer.post(); the server reads the orbs' positions once per frame
## and the runtime mixes every voice into one player on the bus.
##
## Keys: Up/Down add or remove 100 orbs (removed orbs' sounds stop with
## them), P gives every orb a new pitch (a per-object parameter), S stops
## every sound with a fade, Left/Right turn the listener.
## Command line: -- --selftest runs 2 s with 200 orbs and prints the cost.

const BEE_GRAPH := "res://examples/swarm/bee.wavegraph"

var graph: WaveGraph
var orbs: Array[Node3D] = []
var phases: PackedFloat32Array = []
var label: Label
var camera: Camera3D
var mesh: SphereMesh
var t := 0.0
var selftest := false


func _ready() -> void:
	selftest = "--selftest" in OS.get_cmdline_user_args()
	graph = load(BEE_GRAPH)
	camera = Camera3D.new()
	camera.position = Vector3(0, 2, 0)
	add_child(camera)
	camera.make_current()
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-50, 30, 0)
	add_child(light)
	mesh = SphereMesh.new()
	mesh.radius = 0.15
	mesh.height = 0.3
	label = Label.new()
	label.position = Vector2(16, 16)
	var layer := CanvasLayer.new()
	layer.add_child(label)
	add_child(layer)
	_add(200)
	if selftest:
		_selftest.call_deferred()


func _add(count: int) -> void:
	for i in count:
		var orb := MeshInstance3D.new()
		orb.mesh = mesh
		add_child(orb)
		orbs.append(orb)
		phases.append(randf() * TAU)
		_place(orbs.size() - 1)
		# Each orb's own pitch: a parameter on the object, so every sound
		# posted on it (now or later) gets it.
		WaveGraphServer.set_parameter(orb, "pitch", randf_range(110.0, 330.0))
		WaveGraphServer.post(graph, orb)


func _remove(count: int) -> void:
	for i in mini(count, orbs.size()):
		orbs.pop_back().queue_free() # leaving the tree stops its sound
		phases.resize(orbs.size())


func _place(i: int) -> void:
	var r := 3.0 + float(i % 40) * 1.5
	var a := phases[i] + t * (6.0 / r)
	orbs[i].position = Vector3(cos(a) * r, 1.0 + sin(a * 3.0 + float(i)) * 1.5, sin(a) * r)


func _process(delta: float) -> void:
	t += delta
	for i in orbs.size():
		_place(i)
	var st := WaveGraphServer.get_stats()
	label.text = "%d objects, %d sounds, one player\nmain thread: %d us per frame\naudio thread: %.0f us per callback (max %.0f)\nUp/Down: +/-100 orbs   P: new pitches   S: stop all   Left/Right: turn" % [
		st.objects, st.voices, st.update_usec, st.mix_usec_per_call, st.mix_usec_max]


func _unhandled_input(event: InputEvent) -> void:
	if not (event is InputEventKey and event.pressed and not event.echo):
		return
	match event.keycode:
		KEY_UP:
			_add(100)
		KEY_DOWN:
			_remove(100)
		KEY_P:
			for orb in orbs:
				WaveGraphServer.set_parameter(orb, "pitch", randf_range(110.0, 330.0))
		KEY_S:
			for orb in orbs:
				WaveGraphServer.stop_all(orb, 0.5)
		KEY_LEFT:
			camera.rotate_y(0.3)
		KEY_RIGHT:
			camera.rotate_y(-0.3)


func _selftest() -> void:
	WaveGraphServer.reset_stats()
	await get_tree().create_timer(2.0).timeout
	var st := WaveGraphServer.get_stats()
	print("SWARM objects=%d voices=%d main_update_us_avg=%.1f mix_us_per_callback=%.1f" % [st.objects, st.voices, st.update_usec_average, st.mix_usec_per_call])
	for orb in orbs:
		WaveGraphServer.stop_all(orb, 0.05)
	WaveGraphServer.set_output_enabled(false)
	await get_tree().create_timer(0.2).timeout
	get_tree().quit(0)
