extends Node3D
## The world example: a car-like drone drives past the listener (Doppler and
## a whoosh, through the passby_whoosh sub-graph), a humming machine sits in
## a hall behind a wall (occlusion muffles it, the hall's reverb zone swaps
## its reverb), crates fall and hit the floor (WaveGraphImpactEmitter), and
## captions show where sounds come from (caption_ui.gd).
##
## Keys: Left/Right turn the listener, W toggles the wall, Space drops a crate.
## Command line: -- --selftest runs for two seconds and checks it all moved.

const PASSBY := preload("res://examples/world/world_passby.wavegraph")
const HUM := preload("res://examples/world/world_occlusion.wavegraph")
const IMPACT := preload("res://examples/world/impact.wavegraph")
const CaptionUI := preload("res://examples/world/caption_ui.gd")

var listener: Camera3D
var car: AudioStreamPlayer3D
var hum: AudioStreamPlayer3D
var wall: StaticBody3D
var info: Label
var t := 0.0
var impacts := 0


func _ready() -> void:
	listener = Camera3D.new()
	listener.position = Vector3(0, 1.6, 0)
	add_child(listener)
	listener.make_current()
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-50, 30, 0)
	add_child(light)
	_box(Vector3(0, -0.5, 0), Vector3(80, 1, 80), Color("3b3f45"), true) # floor

	# The road: a drone driving past at 25 m/s, 6 m in front.
	car = _player(PASSBY, Vector3(-60, 1, -6))
	car.add_child(_mesh(Vector3(2, 1, 4), Color("d9644a")))
	_emitter(car)
	car.play()

	# The hall: a machine 14 m to the right, behind a wall, inside a zone.
	hum = _player(HUM, Vector3(14, 1, 2))
	hum.add_child(_mesh(Vector3(1, 1, 1), Color("7fb0e0")))
	_emitter(hum)
	hum.play()
	wall = _box(Vector3(7, 2, 2), Vector3(0.5, 4, 8), Color("8a8f98"), true)
	var hall := WaveGraphReverbZone3D.new()
	hall.zone = 2
	hall.zone_name = "Hall"
	var hs := CollisionShape3D.new()
	hs.shape = BoxShape3D.new()
	(hs.shape as BoxShape3D).size = Vector3(12, 6, 12)
	hall.add_child(hs)
	hall.position = Vector3(14, 2, 2)
	add_child(hall)

	add_child(CaptionUI.new())
	info = Label.new()
	info.position = Vector2(16, 12)
	add_child(info)
	if "--selftest" in OS.get_cmdline_user_args():
		_selftest()


func _physics_process(delta: float) -> void:
	t += delta
	car.position.x += 25.0 * delta
	if car.position.x > 60.0:
		car.position.x = -60.0
		car.stop()
		car.play()
	if Input.is_key_pressed(KEY_LEFT):
		listener.rotate_y(delta * 1.5)
	if Input.is_key_pressed(KEY_RIGHT):
		listener.rotate_y(-delta * 1.5)
	var ce: WaveGraphEmitter3D = car.get_child(1)
	var he: WaveGraphEmitter3D = hum.get_child(1)
	info.text = "Car: %5.1f m  %+4.0f°  %+5.1f m/s\nMachine: %5.1f m  %+4.0f°  occlusion %.2f  room %d\nImpacts: %d\n←/→ turn   W wall   Space crate" % [
		ce.distance, ce.azimuth, ce.approach_speed, he.distance, he.azimuth, he.occlusion, he.room, impacts]


func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and not event.echo:
		if event.keycode == KEY_W:
			wall.visible = not wall.visible
			wall.process_mode = Node.PROCESS_MODE_INHERIT if wall.visible else Node.PROCESS_MODE_DISABLED
			(wall.get_child(0) as CollisionShape3D).disabled = not wall.visible
		elif event.keycode == KEY_SPACE:
			drop_crate()


## A crate that falls onto the floor in front of the listener and sounds
## by itself (WaveGraphImpactEmitter + impact.wavegraph).
func drop_crate() -> RigidBody3D:
	var body := RigidBody3D.new()
	body.mass = 8.0
	body.position = Vector3(randf_range(-2, 2), 4, -4)
	var cs := CollisionShape3D.new()
	cs.shape = BoxShape3D.new()
	body.add_child(cs)
	body.add_child(_mesh(Vector3.ONE, Color("b98a52")))
	var p := AudioStreamPlayer3D.new()
	p.stream = IMPACT
	body.add_child(p)
	_emitter(p)
	var ie := WaveGraphImpactEmitter.new()
	ie.material = 0 # wood
	ie.impact.connect(func(_s: float, _m: float, _o: Node) -> void: impacts += 1)
	body.add_child(ie)
	add_child(body)
	get_tree().create_timer(8.0).timeout.connect(body.queue_free)
	return body


func _player(stream: AudioStream, pos: Vector3) -> AudioStreamPlayer3D:
	var p := AudioStreamPlayer3D.new()
	p.stream = stream
	p.position = pos
	p.unit_size = 6.0
	add_child(p)
	return p


func _emitter(p: AudioStreamPlayer3D) -> WaveGraphEmitter3D:
	var e := WaveGraphEmitter3D.new()
	p.add_child(e)
	return e


func _mesh(size: Vector3, color: Color) -> MeshInstance3D:
	var m := MeshInstance3D.new()
	var box := BoxMesh.new()
	box.size = size
	var mat := StandardMaterial3D.new()
	mat.albedo_color = color
	box.material = mat
	m.mesh = box
	return m


func _box(pos: Vector3, size: Vector3, color: Color, solid: bool) -> StaticBody3D:
	var b := StaticBody3D.new()
	b.position = pos
	if solid:
		var cs := CollisionShape3D.new()
		cs.shape = BoxShape3D.new()
		(cs.shape as BoxShape3D).size = size
		b.add_child(cs)
	b.add_child(_mesh(size, color))
	add_child(b)
	return b


func _selftest() -> void:
	drop_crate()
	await get_tree().create_timer(2.0).timeout
	var ce: WaveGraphEmitter3D = car.get_child(1)
	var he: WaveGraphEmitter3D = hum.get_child(1)
	var ok := ce.distance > 0.0 and he.occlusion > 0.5 and he.room == 2 and impacts > 0
	print("SELFTEST world: car %.1f m, machine occlusion %.2f room %d, impacts %d" % [ce.distance, he.occlusion, he.room, impacts])
	print("SELFTEST RESULT: ", "PASS" if ok else "FAIL")
	set_physics_process(false)
	for p in find_children("*", "AudioStreamPlayer3D", true, false):
		p.stop()
	await get_tree().create_timer(0.2).timeout # let the audio server release the voices
	get_tree().quit(0 if ok else 1)
