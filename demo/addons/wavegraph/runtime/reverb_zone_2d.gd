# SPDX-License-Identifier: Apache-2.0
class_name WaveGraphReverbZone2D
extends Area2D
## A room for WaveGraph sounds in 2D. A WaveGraphEmitter2D whose sound is
## inside this area reports `zone` on Spatial Info's Room output (0 means
## outside every zone). Give it a CollisionShape2D. Where zones overlap, the
## one with the highest Area priority wins.

## The index Spatial Info reports (1, 2, ...).
@export_range(0, 64) var zone := 1
## A name for your own code and the editor.
@export var zone_name := ""


func _init() -> void:
	add_to_group(&"wavegraph_reverb_zones")
	monitoring = false
