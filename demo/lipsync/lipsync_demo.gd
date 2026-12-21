# SPDX-License-Identifier: Apache-2.0
class_name LipSyncDemo
extends Node
## Shared by the lip sync demos: plays the two lines of dialogue.wavegraph one
## after the other (the "line" input picks the clip) and shows the viseme the
## WaveGraphLipSync node reports. Space replays.
##
## Each clip has a .wgvisemes sidecar next to it (made with
## `wgtool lipsync lipsync/lines` or WaveGraph Studio); the runtime loads it
## with the clip. Exported games need "*.wgvisemes" in the export preset's
## non-resource filter.

@export var voice: NodePath
@export var lipsync: NodePath
@export var label: NodePath

var _line := 0


func _ready() -> void:
	var player := get_node(voice)
	player.finished.connect(_next)
	var sync := get_node(lipsync) as WaveGraphLipSync
	sync.visemes_changed.connect(_on_visemes)
	await get_tree().create_timer(0.4).timeout
	_play(0)


func _play(line: int) -> void:
	_line = line
	var player := get_node(voice)
	player.set("parameters/line", line)
	player.play()


func _next() -> void:
	await get_tree().create_timer(0.6).timeout
	_play((_line + 1) % 2)


func _on_visemes(viseme: String, _weights: PackedFloat32Array) -> void:
	var l := get_node_or_null(label) as Label
	if l:
		var sync := get_node(lipsync) as WaveGraphLipSync
		l.text = "line %d   viseme %s   mouth %s" % [_line + 1, viseme, sync.get_mouth_shape()]


func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and event.keycode == KEY_SPACE:
		_play(_line)
