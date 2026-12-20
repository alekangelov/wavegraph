extends Control
## Interactive music example: states (explore, combat, silence), a drum-fill
## bridge, two stingers and an intensity layer, all from music.wavemusic.
## Command line: -- --selftest plays it briefly and checks the events.

const MUSIC := preload("res://examples/music/music.wavemusic")

var player: AudioStreamPlayer
var status: Label
var beat_light: ColorRect
var log_label: Label
var lines: PackedStringArray = []


func _ready() -> void:
	player = AudioStreamPlayer.new()
	player.stream = MUSIC
	add_child(player)
	MUSIC.beat.connect(_on_beat)
	MUSIC.state_changed.connect(func(from: String, to: String) -> void: _log("state %s -> %s" % [from if from != "" else "(start)", to]))
	MUSIC.segment_started.connect(func(segment: String, state: String) -> void: _log("segment %s (%s)" % [segment, state]))
	MUSIC.marker.connect(func(marker_name: String, segment: String) -> void: _log("marker %s in %s" % [marker_name, segment]))
	MUSIC.stinger_played.connect(func(stinger: String) -> void: _log("stinger %s" % stinger))
	_build_ui()
	player.play()
	if "--selftest" in OS.get_cmdline_user_args():
		_selftest()


func _on_beat(bar: int, beat: int) -> void:
	beat_light.color = Color("f2c14e") if beat == 1 else Color("5c8dd6")
	create_tween().tween_property(beat_light, "color", Color("2b2d31"), 0.25)


func _log(line: String) -> void:
	lines.append(line)
	if lines.size() > 10:
		lines = lines.slice(lines.size() - 10)
	log_label.text = "\n".join(lines)


func _process(_delta: float) -> void:
	var p: Dictionary = MUSIC.get_position()
	if p.get("playing", false):
		status.text = "%s / %s   bar %d beat %d   %.0f BPM   %.1f s" % [p.state, p.segment if p.segment != "" else "-", p.bar, p.beat, p.bpm, p.time]
	else:
		status.text = "stopped"


func _build_ui() -> void:
	set_anchors_preset(Control.PRESET_FULL_RECT)
	var bg := ColorRect.new()
	bg.color = Color("1e1f22")
	bg.set_anchors_preset(Control.PRESET_FULL_RECT)
	add_child(bg)
	var box := VBoxContainer.new()
	box.position = Vector2(32, 24)
	box.custom_minimum_size = Vector2(640, 0)
	box.add_theme_constant_override("separation", 10)
	add_child(box)
	var title := Label.new()
	title.text = "Interactive music"
	title.add_theme_font_size_override("font_size", 26)
	box.add_child(title)
	var about := Label.new()
	about.text = "One WaveGraphMusic: explore (two segments, random, no repeats) and combat states. Explore -> combat waits for the next bar and plays a drum fill; combat -> explore waits for the half-way marker. Intensity brings in the drums (explore) and the lead (combat). Stingers land on the next beat or bar."
	about.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	about.custom_minimum_size = Vector2(640, 0)
	box.add_child(about)
	var row := HBoxContainer.new()
	box.add_child(row)
	for state in ["explore", "combat", "silence"]:
		var b := Button.new()
		b.text = state.capitalize()
		b.pressed.connect(func() -> void: MUSIC.set_state(state))
		row.add_child(b)
	for stinger in ["hit", "victory"]:
		var b := Button.new()
		b.text = "Stinger: " + stinger
		b.pressed.connect(func() -> void: MUSIC.play_stinger(stinger))
		row.add_child(b)
	var slider_row := HBoxContainer.new()
	box.add_child(slider_row)
	var sl := Label.new()
	sl.text = "Intensity"
	slider_row.add_child(sl)
	var slider := HSlider.new()
	slider.min_value = 0.0
	slider.max_value = 1.0
	slider.step = 0.01
	slider.value = 0.3
	slider.custom_minimum_size = Vector2(300, 0)
	slider.value_changed.connect(func(v: float) -> void: player.set("parameters/intensity", v))
	slider_row.add_child(slider)
	beat_light = ColorRect.new()
	beat_light.color = Color("2b2d31")
	beat_light.custom_minimum_size = Vector2(640, 12)
	box.add_child(beat_light)
	status = Label.new()
	box.add_child(status)
	log_label = Label.new()
	log_label.modulate = Color(1, 1, 1, 0.7)
	box.add_child(log_label)
	var back := Button.new()
	back.text = "Back to examples"
	back.pressed.connect(func() -> void: get_tree().change_scene_to_file("res://examples/menu.tscn"))
	box.add_child(back)


func _selftest() -> void:
	var beats := [0]
	MUSIC.beat.connect(func(_bar: int, _beat: int) -> void: beats[0] += 1)
	await get_tree().create_timer(1.2).timeout
	MUSIC.set_state("combat")
	MUSIC.play_stinger("hit")
	await get_tree().create_timer(3.0).timeout
	var ok: bool = beats[0] >= 6 and MUSIC.get_state() == "combat"
	print("MUSIC EXAMPLE selftest: %s (beats %d, state %s)" % ["ok" if ok else "FAILED", beats[0], MUSIC.get_state()])
	get_tree().quit(0 if ok else 1)
