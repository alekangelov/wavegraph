# SPDX-License-Identifier: Apache-2.0
class_name WaveGraphPortal
extends Area3D
## An opening between two WaveGraphRooms (a doorway, a window, a hatch), or
## between a room and the outside. Sound from one room reaches the other
## through it: the path is pulled tight through the opening, bends around
## its edges (diffraction: quieter and duller the more it bends) and is
## longer than the straight line. Set `open` from a door's script: 0 closes
## the portal (the wall's occlusion applies again).
##
## The opening is the node's local XY plane (its normal is local Z), `size`
## wide and high, or the size of a BoxShape3D child when there is one. The
## two rooms are found at the opening's centre, a little in front of and
## behind it, unless room_a / room_b say otherwise.

## Width and height of the opening, in metres (a BoxShape3D child's x and y win).
@export var size := Vector2(1.0, 2.0)
## 0: closed (impassable) .. 1: fully open. Between, the opening muffles like
## partial occlusion.
@export_range(0.0, 1.0) var open := 1.0
## The room zone indices on each side; -1 finds them (0 is the outside).
@export var room_a := -1
@export var room_b := -1
## How far in front of and behind the opening the rooms are looked up.
@export var probe_depth := 0.5
## Physics layers searched for rooms.
@export_flags_3d_physics var room_mask := 0xFFFFFFFF


func _init() -> void:
	add_to_group(&"wavegraph_portals")
	monitoring = false
	monitorable = false


## Opening width and height (metres, scale included).
func get_opening_size() -> Vector2:
	var s := size
	for c in get_children():
		var cs := c as CollisionShape3D
		if cs and cs.shape is BoxShape3D:
			var b := (cs.shape as BoxShape3D).size
			s = Vector2(b.x, b.y)
			break
	var sc := global_transform.basis.get_scale()
	return Vector2(s.x * sc.x, s.y * sc.y)


## The two rooms this portal joins (zone indices, 0 = outside).
func get_rooms() -> Vector2i:
	var a := room_a
	var b := room_b
	if a < 0 or b < 0:
		var n := global_transform.basis.z.normalized()
		var c := global_transform.origin
		if a < 0:
			a = WaveGraphAcoustics.room_at(get_world_3d(), c + n * probe_depth, room_mask)
		if b < 0:
			b = WaveGraphAcoustics.room_at(get_world_3d(), c - n * probe_depth, room_mask)
	return Vector2i(a, b)


## The portal for WaveGraphSpatial.solve_propagation().
func describe() -> Dictionary:
	var t := global_transform
	return {
		"center": t.origin,
		"normal": t.basis.z.normalized(),
		"right": t.basis.x.normalized(),
		"size": get_opening_size(),
		"rooms": get_rooms(),
		"open": open,
		"name": name,
	}
