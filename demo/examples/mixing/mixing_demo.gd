extends Control
## Mixing example: a music bed, dialogue that ducks it, and two snapshots
## (Underwater, Pause menu) fading in and out by priority.
##
## Command line: -- --selftest pushes the snapshots, speaks a line and prints
## the bus levels.

const MUSIC := preload("res://examples/mixing/music.wavegraph")
const DIALOGUE := preload("res://examples/mixing/dialogue.wavegraph")
const UNDERWATER := preload("res://examples/mixing/underwater.tres")
const PAUSE_MENU := preload("res://examples/mixing/pause_menu.tres")
const DUCK := preload("res://examples/mixing/duck_music_under_dialogue.tres")
## Categories (dialogue: one voice, refuse_new) and the duck rule above. A game
## names its settings file in Project Settings > wavegraph/mixing/settings and
## the mixer applies it at startup; this example applies its own.
const SETTINGS := preload("res://examples/mixing/mix_settings.tres")

var mixer: WaveGraphMixer
var music_player: AudioStreamPlayer
var voice_player: AudioStreamPlayer
var status: Label


func _ready() -> void:
	set_anchors_preset(Control.PRESET_FULL_RECT)
	mixer = WaveGraphMixer.get_singleton()
	_ensure_buses()
	# One line of dialogue at a time; a new line waits for the current one.
	# The settings also add the duck rule.
	mixer.apply_settings(SETTINGS)

	music_player = AudioStreamPlayer.new()
	music_player.stream = MUSIC
	music_player.bus = "Music"
	add_child(music_player)
	voice_player = AudioStreamPlayer.new()
	voice_player.stream = DIALOGUE
	voice_player.bus = "Dialogue"
	voice_player.max_polyphony = 2
	add_child(voice_player)
	mixer.track_player(music_player)
	mixer.track_player(voice_player)
	music_player.play()
	_build_ui()
	if "--selftest" in OS.get_cmdline_user_args():
		_selftest()


func _exit_tree() -> void:
	mixer.remove_duck_rule(DUCK)
	mixer.clear_snapshots(0.0)
	mixer.release_bus("Music")
	mixer.release_bus("Dialogue")


## The demo's bus layout (default_bus_layout.tres) has these buses; this is a
## fallback for a project without them.
func _ensure_buses() -> void:
	for bus_name in ["Music", "Dialogue"]:
		if AudioServer.get_bus_index(bus_name) < 0:
			AudioServer.add_bus()
			AudioServer.set_bus_name(AudioServer.bus_count - 1, bus_name)
	var music := AudioServer.get_bus_index("Music")
	if AudioServer.get_bus_effect_count(music) == 0:
		var lp := AudioEffectLowPassFilter.new()
		lp.cutoff_hz = 20000.0
		AudioServer.add_bus_effect(music, lp)
		AudioServer.set_bus_effect_enabled(music, 0, false) # Underwater switches it on


func speak() -> void:
	voice_player.play()


func toggle(snapshot: WaveGraphMixSnapshot, on: bool, priority: int) -> void:
	if on:
		mixer.push_snapshot(snapshot, 400.0, priority)
	else:
		mixer.pop_snapshot(snapshot, 400.0)


func _build_ui() -> void:
	var bg := ColorRect.new()
	bg.color = Color("1e1f22")
	bg.set_anchors_preset(Control.PRESET_FULL_RECT)
	add_child(bg)
	var box := VBoxContainer.new()
	box.position = Vector2(40, 40)
	box.add_theme_constant_override("separation", 10)
	add_child(box)
	var t := Label.new()
	t.text = "Mixing"
	t.add_theme_font_size_override("font_size", 26)
	box.add_child(t)
	var d := Label.new()
	d.text = "Music plays on the Music bus. Speak plays a line of dialogue (category \"dialogue\", one at a time):\nthe duck rule pulls the music down 12 dB while it talks. Underwater (priority 0) muffles the music;\nPause menu (priority 10) wins over it and mutes the dialogue bus."
	box.add_child(d)
	var row := HBoxContainer.new()
	box.add_child(row)
	var b := Button.new()
	b.text = "Speak"
	b.pressed.connect(speak)
	row.add_child(b)
	for s in [["Underwater", UNDERWATER, 0], ["Pause menu", PAUSE_MENU, 10]]:
		var c := CheckButton.new()
		c.text = s[0]
		c.toggled.connect(func(on: bool) -> void: toggle(s[1], on, s[2]))
		row.add_child(c)
	var back := Button.new()
	back.text = "Back"
	back.pressed.connect(func() -> void: get_tree().change_scene_to_file("res://examples/menu.tscn"))
	row.add_child(back)
	status = Label.new()
	box.add_child(status)


func _process(_delta: float) -> void:
	var music := AudioServer.get_bus_index("Music")
	var lines := PackedStringArray()
	lines.append("Music bus %.1f dB%s, duck %.1f dB" % [AudioServer.get_bus_volume_db(music),
		"  (low-pass %.0f Hz)" % AudioServer.get_bus_effect(music, 0).get("cutoff_hz") if AudioServer.is_bus_effect_enabled(music, 0) else "",
		mixer.get_duck_db(DUCK)])
	lines.append("Dialogue bus %s" % ("muted" if AudioServer.is_bus_mute(AudioServer.get_bus_index("Dialogue")) else "open"))
	for s in mixer.get_active_snapshots():
		lines.append("snapshot %s  weight %.2f" % [s.resource_path.get_file(), mixer.get_snapshot_weight(s)])
	var stats := mixer.get_stats()
	lines.append("voices %d (virtual %d), refused %d" % [stats.voices, stats.virtual_voices, stats.refusals])
	status.text = "\n".join(lines)


func _selftest() -> void:
	speak()
	toggle(UNDERWATER, true, 0)
	await get_tree().create_timer(0.8).timeout
	_process(0.0)
	print("MIXING SELFTEST\n" + status.text)
	toggle(PAUSE_MENU, true, 10)
	await get_tree().create_timer(0.8).timeout
	_process(0.0)
	print(status.text)
	get_tree().quit()
