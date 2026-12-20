# SPDX-License-Identifier: Apache-2.0
class_name WaveGraphReverbZone3D
extends Area3D
## A room for WaveGraph sounds. A WaveGraphEmitter3D whose sound is inside
## this area reports `zone` on Spatial Info's Room output (0 means outside
## every zone). Give it a CollisionShape3D. Where zones overlap, the one with
## the highest Area priority wins.

## The index Spatial Info reports (1, 2, ...). Match it in your graph, e.g.
## State Blend: A = outside, B = zone 1, C = zone 2.
@export_range(0, 64) var zone := 1
## A name for your own code and the editor.
@export var zone_name := ""


func _init() -> void:
	add_to_group(&"wavegraph_reverb_zones")
	monitoring = false # point queries find it; it needs no overlap signals
