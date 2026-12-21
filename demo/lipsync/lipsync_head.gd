# SPDX-License-Identifier: Apache-2.0
class_name LipSyncHead
extends Node3D
## A small stylized head built in code (self-made, CC0): a skin sphere, eyes,
## and a mouth mesh with ARKit blendshapes (jawOpen, mouthClose, mouthFunnel,
## mouthPucker, mouthSmile*, mouthStretch*, mouthRoll*, mouthPress*,
## mouthLowerDown*, mouthUpperUp*, mouthShrugUpper) for WaveGraphLipSync.

const ARKIT := [
	"jawOpen", "mouthClose", "mouthFunnel", "mouthPucker",
	"mouthSmileLeft", "mouthSmileRight", "mouthStretchLeft", "mouthStretchRight",
	"mouthRollLower", "mouthRollUpper", "mouthPressLeft", "mouthPressRight",
	"mouthLowerDownLeft", "mouthLowerDownRight", "mouthUpperUpLeft", "mouthUpperUpRight",
	"mouthShrugUpper",
]
const N := 40 # points around each lip ring

var mouth: MeshInstance3D


func _init() -> void:
	var skin := StandardMaterial3D.new()
	skin.albedo_color = Color(0.91, 0.72, 0.58)
	skin.roughness = 0.7
	var head := MeshInstance3D.new()
	var sphere := SphereMesh.new()
	sphere.radius = 1.0
	sphere.height = 2.3
	head.mesh = sphere
	head.material_override = skin
	add_child(head)
	for side: float in [-1.0, 1.0]:
		var white := MeshInstance3D.new()
		var ball := SphereMesh.new()
		ball.radius = 0.16
		ball.height = 0.28
		white.mesh = ball
		var wm := StandardMaterial3D.new()
		wm.albedo_color = Color(0.97, 0.97, 0.97)
		white.material_override = wm
		white.position = Vector3(0.36 * side, 0.32, 0.86)
		add_child(white)
		var pupil := MeshInstance3D.new()
		var pb := SphereMesh.new()
		pb.radius = 0.07
		pb.height = 0.14
		pupil.mesh = pb
		var pm := StandardMaterial3D.new()
		pm.albedo_color = Color(0.15, 0.2, 0.3)
		pupil.material_override = pm
		pupil.position = Vector3(0.36 * side, 0.32, 1.0)
		add_child(pupil)
	mouth = MeshInstance3D.new()
	mouth.name = "Mouth"
	mouth.mesh = _mouth_mesh()
	mouth.position = Vector3(0, -0.45, 0.93)
	add_child(mouth)


## Lip ring point i (0..N-1) at rest: outer ring (lip edge) or inner (opening).
func _ring(i: int, outer: bool) -> Vector3:
	var a := TAU * float(i) / float(N)
	var rx := 0.34 if outer else 0.25
	var ry := 0.15 if outer else 0.025
	return Vector3(cos(a) * rx, sin(a) * ry, (0.06 if outer else 0.03) * (1.0 - absf(cos(a)) * 0.6))


## The same point moved by one blendshape at full weight.
func _shaped(p: Vector3, i: int, outer: bool, shape: String) -> Vector3:
	var a := TAU * float(i) / float(N)
	var c := cos(a)
	var s := sin(a)
	var lower := maxf(0.0, -s)
	var upper := maxf(0.0, s)
	var left := pow(maxf(0.0, -c), 3.0)
	var right := pow(maxf(0.0, c), 3.0)
	var q := p
	match shape:
		"jawOpen":
			q.y -= (0.22 if outer else 0.26) * lower + 0.02
		"mouthClose":
			if not outer:
				q.y = 0.0
		"mouthFunnel":
			q.x *= 0.7
			q.z += 0.06
			if not outer:
				q.y += 0.06 * signf(s)
		"mouthPucker":
			q.x *= 0.5
			q.y *= 0.8
			q.z += 0.12
		"mouthSmileLeft":
			q += Vector3(-0.05, 0.07, 0.0) * left
		"mouthSmileRight":
			q += Vector3(0.05, 0.07, 0.0) * right
		"mouthStretchLeft":
			q.x -= 0.08 * left
		"mouthStretchRight":
			q.x += 0.08 * right
		"mouthRollLower":
			if outer:
				q += Vector3(0, 0.05, -0.04) * lower
		"mouthRollUpper":
			if outer:
				q += Vector3(0, -0.04, -0.04) * upper
		"mouthPressLeft", "mouthPressRight":
			var w := maxf(0.0, -c) if shape == "mouthPressLeft" else maxf(0.0, c)
			w = 0.5 + 0.5 * w
			if outer:
				q.y *= 1.0 - 0.35 * w
			else:
				q.y *= 1.0 - w
		"mouthLowerDownLeft":
			q.y -= 0.09 * lower * (0.4 + 0.6 * maxf(0.0, -c))
		"mouthLowerDownRight":
			q.y -= 0.09 * lower * (0.4 + 0.6 * maxf(0.0, c))
		"mouthUpperUpLeft":
			q.y += 0.07 * upper * (0.4 + 0.6 * maxf(0.0, -c))
		"mouthUpperUpRight":
			q.y += 0.07 * upper * (0.4 + 0.6 * maxf(0.0, c))
		"mouthShrugUpper":
			q.y += 0.03 * upper
	return q


func _mouth_mesh() -> ArrayMesh:
	var m := ArrayMesh.new()
	# Shapes hold whole target positions (blended from the base by weight).
	m.blend_shape_mode = Mesh.BLEND_SHAPE_MODE_NORMALIZED
	for n: String in ARKIT:
		m.add_blend_shape(n)
	# Surface 0: the lips (a band between the outer and inner rings).
	var lips := _lip_arrays("")
	var lip_shapes := []
	for n: String in ARKIT:
		lip_shapes.append(_lip_arrays(n))
	m.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, lips, lip_shapes)
	var lip_mat := StandardMaterial3D.new()
	lip_mat.albedo_color = Color(0.72, 0.3, 0.33)
	lip_mat.roughness = 0.5
	lip_mat.cull_mode = BaseMaterial3D.CULL_DISABLED
	m.surface_set_material(0, lip_mat)
	# Surface 1: the dark opening (a fan inside the inner ring).
	var hole := _hole_arrays("")
	var hole_shapes := []
	for n: String in ARKIT:
		hole_shapes.append(_hole_arrays(n))
	m.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, hole, hole_shapes)
	var hole_mat := StandardMaterial3D.new()
	hole_mat.albedo_color = Color(0.16, 0.05, 0.07)
	hole_mat.cull_mode = BaseMaterial3D.CULL_DISABLED
	m.surface_set_material(1, hole_mat)
	return m


func _point(i: int, outer: bool, shape: String) -> Vector3:
	var p := _ring(i % N, outer)
	return p if shape == "" else _shaped(p, i % N, outer, shape)


func _lip_arrays(shape: String) -> Array:
	var v := PackedVector3Array()
	var nrm := PackedVector3Array()
	for i in N:
		var o0 := _point(i, true, shape)
		var o1 := _point(i + 1, true, shape)
		var i0 := _point(i, false, shape)
		var i1 := _point(i + 1, false, shape)
		v.append_array([o0, i0, o1, o1, i0, i1])
	for k in v.size():
		nrm.append(Vector3(0, 0, 1))
	var a := []
	a.resize(Mesh.ARRAY_MAX)
	a[Mesh.ARRAY_VERTEX] = v
	a[Mesh.ARRAY_NORMAL] = nrm
	return a


func _hole_arrays(shape: String) -> Array:
	var v := PackedVector3Array()
	var nrm := PackedVector3Array()
	var center := Vector3(0, 0, 0.0)
	if shape == "jawOpen":
		center.y -= 0.17
	elif shape == "mouthPucker":
		center.z += 0.1
	for i in N:
		v.append_array([center, _point(i + 1, false, shape), _point(i, false, shape)])
	for k in v.size():
		nrm.append(Vector3(0, 0, 1))
	var a := []
	a.resize(Mesh.ARRAY_MAX)
	a[Mesh.ARRAY_VERTEX] = v
	a[Mesh.ARRAY_NORMAL] = nrm
	return a
