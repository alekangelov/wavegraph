extends Control
## The examples menu (the demo's main scene).
## Command line: -- --selftest runs the footsteps self-test; -- --run-test=<name>
## runs one of the test scenes (exported builds can't take a scene path).

const EXAMPLES := [
	["Footsteps", "res://footsteps_demo.tscn", "Two surfaces, overlapping steps, speed drives loudness."],
	["Weapon", "res://examples/weapon/weapon.tscn", "Layered shot with exact timing and a distance control."],
	["Engine", "res://examples/engine/engine.tscn", "Loops that follow RPM without clicks."],
	["Ambience", "res://examples/ambience/ambience.tscn", "Endless forest and cave, crossfading between them."],
	["UI blip", "res://examples/ui/ui.tscn", "Pitch variation and a double-click guard."],
	["Laser", "res://examples/laser/laser.tscn", "Pure synthesis fired from game code with a trigger input."],
	["Mixing", "res://examples/mixing/mixing.tscn", "Snapshots and dialogue ducking the music."],
	["World", "res://examples/world/world.tscn", "Doppler pass-by, occlusion, reverb zones, impacts and captions."],
	["Music", "res://examples/music/music.tscn", "Interactive music: states, a bridge, stingers and an intensity layer."],
	["Swarm", "res://examples/swarm/swarm.tscn", "Hundreds of sounds on moving objects, one player: WaveGraphServer."],
]


func _ready() -> void:
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--run-test="):
			get_tree().change_scene_to_file.call_deferred("res://tests/%s.tscn" % arg.get_slice("=", 1))
			return
		if arg == "--selftest":
			get_tree().change_scene_to_file.call_deferred("res://footsteps_demo.tscn")
			return
		if arg.begins_with("--example="):
			get_tree().change_scene_to_file.call_deferred("res://examples/%s/%s.tscn" % [arg.get_slice("=", 1), arg.get_slice("=", 1)])
			return
	set_anchors_preset(Control.PRESET_FULL_RECT)
	var bg := ColorRect.new()
	bg.color = Color("1e1f22")
	bg.set_anchors_preset(Control.PRESET_FULL_RECT)
	add_child(bg)
	var center := CenterContainer.new()
	center.set_anchors_preset(Control.PRESET_FULL_RECT)
	add_child(center)
	var box := VBoxContainer.new()
	box.add_theme_constant_override("separation", 12)
	center.add_child(box)
	var t := Label.new()
	t.text = "WaveGraph examples"
	t.add_theme_font_size_override("font_size", 28)
	box.add_child(t)
	for e in EXAMPLES:
		var b := Button.new()
		b.text = "%s — %s" % [e[0], e[2]]
		b.alignment = HORIZONTAL_ALIGNMENT_LEFT
		b.custom_minimum_size = Vector2(620, 44)
		b.pressed.connect(func() -> void: get_tree().change_scene_to_file(e[1]))
		box.add_child(b)
