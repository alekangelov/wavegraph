extends Node
## A small game for trying Live Link (docs/workflow.md): it walks on
## footsteps.wavegraph and revs examples/engine/engine.wavegraph, so Studio's
## Connect dialog finds it, edits reach it live, the profiler has voices to
## show and Record game has parameter writes to capture.
##
##   godot --path demo res://tools/live_link_demo.tscn [-- --quit-after=60 --live-port=9871]

var steps: AudioStreamPlayer
var engine: AudioStreamPlayer
var t := 0.0
var next_step := 0.0
var surface := 0
var quit_after := -1.0


func _ready() -> void:
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--quit-after="):
			quit_after = float(arg.get_slice("=", 1))
		elif arg.begins_with("--live-port="):
			# Another port than the project setting (several games, scripted checks).
			WaveGraph.live_link_listen(int(arg.get_slice("=", 1)))
	steps = AudioStreamPlayer.new()
	steps.stream = load("res://footsteps.wavegraph")
	steps.max_polyphony = 4
	add_child(steps)
	engine = AudioStreamPlayer.new()
	engine.stream = load("res://examples/engine/engine.wavegraph")
	add_child(engine)
	engine.play()
	print("live_link_demo: Live Link port %d" % WaveGraph.get_live_link_port())


func _process(delta: float) -> void:
	t += delta
	if t >= next_step:
		next_step = t + 0.45
		surface = 1 - surface
		steps.set("parameters/surface", surface)
		steps.set("parameters/speed", 0.5 + 0.4 * sin(t * 0.7))
		steps.play()
	engine.set("parameters/rpm", 0.5 + 0.5 * sin(t * 0.4))
	if quit_after > 0.0 and t > quit_after:
		set_process(false)
		_quit()


func _quit() -> void:
	# Voices still playing at exit keep their graphs alive past Godot's leak
	# check: stop them and give the mixer a moment to let go.
	steps.stop()
	engine.stop()
	remove_child(steps)
	remove_child(engine)
	steps.free()
	engine.free()
	await get_tree().create_timer(0.25).timeout
	get_tree().quit()
