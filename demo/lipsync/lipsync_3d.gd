# SPDX-License-Identifier: Apache-2.0
extends Node3D
## The 3D lip sync demo: a code-built head (lipsync_head.gd) whose mouth has
## ARKit blendshapes, driven by WaveGraphLipSync from dialogue.wavegraph.


func _ready() -> void:
	var head := LipSyncHead.new()
	head.name = "Head"
	add_child(head)
	var sync := $LipSync as WaveGraphLipSync
	sync.target = sync.get_path_to(head.mouth)
