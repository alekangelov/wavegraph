# SPDX-License-Identifier: Apache-2.0
class_name WaveGraphRoom
extends WaveGraphReverbZone3D
## A room for WaveGraph sounds: a reverb zone (Spatial Info's Room output)
## that also takes part in propagation. Sounds in another room reach the
## listener through WaveGraphPortal openings (path length, diffraction around
## the opening's edges, the listener's room on Listener room). With
## reflections on, a sound and a listener in this room get first-order early
## reflections off its walls, floor and ceiling (the Early Reflections node),
## each surface absorbing by its material.
##
## Give it a CollisionShape3D with a BoxShape3D: the box is the room (rotate
## and scale the room or the shape freely). Other shapes still work as a zone
## and for portals, without reflections.

## Surface materials (energy absorption at 125 Hz / 1 kHz / 4 kHz).
enum Surface { CONCRETE, BRICK, PLASTER, WOOD, TILE, GLASS, CARPET, CURTAIN, ACOUSTIC_PANEL, GRASS, METAL, CUSTOM }

const ABSORPTION := {
	Surface.CONCRETE: [0.01, 0.02, 0.02],
	Surface.BRICK: [0.03, 0.04, 0.07],
	Surface.PLASTER: [0.013, 0.04, 0.05],
	Surface.WOOD: [0.15, 0.10, 0.07],
	Surface.TILE: [0.01, 0.01, 0.02],
	Surface.GLASS: [0.35, 0.12, 0.04],
	Surface.CARPET: [0.02, 0.37, 0.65],
	Surface.CURTAIN: [0.07, 0.49, 0.55],
	Surface.ACOUSTIC_PANEL: [0.25, 0.85, 0.90],
	Surface.GRASS: [0.11, 0.60, 0.80],
	Surface.METAL: [0.19, 0.06, 0.05],
}

@export_group("Reflections")
## Early reflections for sounds and listeners inside this room.
@export var reflections := true
@export var walls := Surface.PLASTER
@export var floor_material := Surface.WOOD
@export var ceiling := Surface.PLASTER
## Absorption (low, mid, high) of surfaces set to CUSTOM.
@export var custom_absorption := Vector3(0.1, 0.2, 0.3)
## Speed of sound for the reflection delays, m/s.
@export var speed_of_sound := 343.0
@export_group("")


func _init() -> void:
	super()
	add_to_group(&"wavegraph_rooms")


func _ready() -> void:
	# A room scene always has the acoustics scheduler: sounds posted through
	# WaveGraphServer get their occlusion from it even without emitters.
	if not Engine.is_editor_hint():
		WaveGraphAcoustics.get_server(self)


func material_absorption(m: Surface) -> Array:
	if m == Surface.CUSTOM:
		return [custom_absorption.x, custom_absorption.y, custom_absorption.z]
	return ABSORPTION.get(m, [0.05, 0.05, 0.05])


## The room as a box: {transform, size, absorption} for
## WaveGraphSpatial.image_source(), or {} without a BoxShape3D.
func get_acoustic_box() -> Dictionary:
	for c in get_children():
		var cs := c as CollisionShape3D
		if cs and cs.shape is BoxShape3D and not cs.disabled:
			var t := cs.global_transform
			var absorb := PackedFloat32Array()
			# Faces: -x, +x, -y floor, +y ceiling, -z, +z.
			for face in 6:
				var m: Surface = floor_material if face == 2 else (ceiling if face == 3 else walls)
				absorb.append_array(PackedFloat32Array(material_absorption(m)))
			return {"transform": t, "size": (cs.shape as BoxShape3D).size, "absorption": absorb}
	return {}
