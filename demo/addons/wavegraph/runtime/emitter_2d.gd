# SPDX-License-Identifier: Apache-2.0
class_name WaveGraphEmitter2D
extends Node
## Tells a WaveGraph where its sound is in the 2D world. Add it as a child of
## an AudioStreamPlayer2D whose stream is a WaveGraph with a Spatial Info (or
## Caption) node. Every physics frame while the player plays, it measures the
## sound against the listener (the current AudioListener2D, else the camera,
## else the screen centre) and sets the player's hidden parameters: distance
## (metres, from pixels_per_meter), azimuth (degrees, 0 = up/ahead, + right),
## elevation (always 0), approach speed (m/s, + closer), occlusion (0-1, rays
## towards the listener) and the reverb zone (WaveGraphReverbZone2D).
## Rays and zone lookups are rate-limited. See WaveGraphEmitter3D for why
## this is a child node and not a player subclass.

## The player to drive. Empty: the parent.
@export var player: AudioStreamPlayer2D
## Measure against this node instead of the active listener or camera.
@export var listener_override: Node2D
## Pixels in one metre, for distance and speed.
@export var pixels_per_meter := 100.0
@export_group("Occlusion")
## Physics layers that block sound. 0 turns occlusion off.
@export_flags_2d_physics var occlusion_mask := 1
## Rays per check: 1 is a hard line of sight; 3 gives soft edges.
@export_range(1, 3) var occlusion_rays := 3
## How far apart the rays start, in pixels around the source.
@export var occlusion_spread := 24.0
## Ray checks per second.
@export_range(1.0, 60.0) var occlusion_rate_hz := 15.0
## Time constant for occlusion changes, in seconds.
@export var occlusion_smoothing := 0.12
@export_group("Rooms")
## Look up the WaveGraphReverbZone2D the sound is in.
@export var detect_rooms := true
## Physics layers searched for zones.
@export_flags_2d_physics var room_mask := 0xFFFFFFFF
@export_group("")
## Keep measuring while the player is silent (normally skipped to save CPU).
@export var update_when_idle := false
## Register with WaveGraphCaptions (captions carry direction and source).
@export var caption_source := true

var distance := 0.0
var azimuth := 0.0
var elevation := 0.0
var approach_speed := 0.0
var occlusion := 0.0
var room := 0

var _target_occlusion := 0.0
var _ray_timer := 0.0
var _prev_distance := -1.0
var _source_id := 0


## Captions follow the node in and out of the tree (reparenting included).
func _enter_tree() -> void:
	if caption_source and _source_id == 0 and Engine.has_singleton("WaveGraphCaptions"):
		_source_id = Engine.get_singleton("WaveGraphCaptions").register_source(self)


func _ready() -> void:
	if player == null:
		player = get_parent() as AudioStreamPlayer2D
	if player == null:
		push_warning("WaveGraphEmitter2D: add it as a child of an AudioStreamPlayer2D, or set player.")
	if player:
		# Once at the start, so a voice that plays before the first physics frame
		# already has its position and caption source.
		_initial_update.call_deferred()


func _exit_tree() -> void:
	if _source_id > 0 and Engine.has_singleton("WaveGraphCaptions"):
		Engine.get_singleton("WaveGraphCaptions").unregister_source(_source_id)
		_source_id = 0


func _physics_process(delta: float) -> void:
	if player == null or not player.is_inside_tree():
		return
	if not player.playing and not update_when_idle:
		_prev_distance = -1.0
		_ray_timer = 0.0
		return
	update(delta)


## Measures and pushes everything now (call before play() for one-shots).
func update(delta := 0.0) -> void:
	var listener := get_listener_transform()
	var source := player.global_position
	var fresh := _prev_distance < 0.0
	var rel := measure(listener, source, pixels_per_meter)
	distance = rel.x
	azimuth = rel.y
	elevation = 0.0
	if delta > 0.0:
		if _prev_distance >= 0.0:
			approach_speed = lerpf(approach_speed, (_prev_distance - distance) / delta, 1.0 - exp(-delta / 0.06))
		else:
			approach_speed = 0.0
		_prev_distance = distance
	_ray_timer -= delta
	if _ray_timer <= 0.0:
		_ray_timer = 1.0 / maxf(occlusion_rate_hz, 0.1)
		_target_occlusion = cast_occlusion(source, listener.origin)
		if detect_rooms:
			room = find_room(source)
		if fresh or delta <= 0.0:
			occlusion = _target_occlusion
	if delta > 0.0 and not fresh:
		occlusion = lerpf(occlusion, _target_occlusion, 1.0 - exp(-delta / maxf(occlusion_smoothing, 0.001)))
	player.set(&"parameters/_wg_distance", distance)
	player.set(&"parameters/_wg_azimuth", azimuth)
	player.set(&"parameters/_wg_elevation", 0.0)
	player.set(&"parameters/_wg_approach", approach_speed)
	player.set(&"parameters/_wg_occlusion", occlusion)
	player.set(&"parameters/_wg_room", room)
	player.set(&"parameters/_wg_source", _source_id)


## The listener: override, current AudioListener2D, camera, else screen centre.
func get_listener_transform() -> Transform2D:
	if listener_override:
		return listener_override.global_transform
	var vp := player.get_viewport() if player else get_viewport()
	var l := vp.get_audio_listener_2d()
	if l:
		return l.global_transform
	var cam := vp.get_camera_2d()
	if cam:
		return Transform2D(0.0, cam.get_screen_center_position())
	return Transform2D(0.0, vp.get_canvas_transform().affine_inverse() * vp.get_visible_rect().get_center())


## The node get_listener_transform() measures from (null: the screen centre).
func get_listener_node() -> Node2D:
	if listener_override:
		return listener_override
	var vp := player.get_viewport() if player else get_viewport()
	if vp.get_audio_listener_2d():
		return vp.get_audio_listener_2d()
	return vp.get_camera_2d()


## Listener-relative (distance m, azimuth degrees, 0). Azimuth 0 is up (the
## listener's -Y), positive to the right.
static func measure(listener: Transform2D, source: Vector2, px_per_m := 100.0) -> Vector3:
	# Only the listener's rotation counts: a scaled listener (or a scaled parent)
	# mustn't change distances.
	var local := listener.orthonormalized().basis_xform_inv(source - listener.origin)
	var d := local.length()
	if d < 1e-6:
		return Vector3.ZERO
	return Vector3(d / maxf(px_per_m, 1e-6), rad_to_deg(atan2(local.x, -local.y)), 0.0)


func cast_occlusion(source: Vector2, listener: Vector2) -> float:
	if occlusion_mask == 0 or occlusion_rays <= 0:
		return 0.0
	var dir := listener - source
	if dir.length() < 1e-3:
		return 0.0
	var u := dir.orthogonal().normalized() * occlusion_spread
	var starts := [Vector2.ZERO, u, -u]
	var exclude := _exclude_rids()
	var space := player.get_world_2d().direct_space_state
	var hits := 0
	for i in occlusion_rays:
		var q := PhysicsRayQueryParameters2D.create(source + starts[i], listener, occlusion_mask, exclude)
		if not space.intersect_ray(q).is_empty():
			hits += 1
	return float(hits) / float(occlusion_rays)


## The sound's own body and the listener's body don't block it (a camera or
## AudioListener2D usually sits under the player's CharacterBody2D).
func _exclude_rids() -> Array[RID]:
	var out: Array[RID] = []
	for start: Node in [player, get_listener_node()]:
		var n := start
		while n:
			if n is CollisionObject2D:
				out.append((n as CollisionObject2D).get_rid())
				break
			n = n.get_parent()
	return out


func find_room(point: Vector2) -> int:
	var q := PhysicsPointQueryParameters2D.new()
	q.position = point
	q.collide_with_areas = true
	q.collide_with_bodies = false
	q.collision_mask = room_mask
	var best := 0
	var best_priority := -INF
	for hit: Dictionary in player.get_world_2d().direct_space_state.intersect_point(q, 16):
		var c: Object = hit.collider
		if c is Node and (c as Node).is_in_group(&"wavegraph_reverb_zones") and float(c.get("priority")) > best_priority:
			best_priority = float(c.get("priority"))
			best = int(c.get("zone"))
	return best


## How loud this sound is at the listener (0-1), for captions.
func get_caption_loudness() -> float:
	if player == null:
		return 1.0
	var d_px := distance * pixels_per_meter
	if d_px > player.max_distance:
		return 0.0
	var g := pow(1.0 - d_px / maxf(player.max_distance, 1.0), player.attenuation) * db_to_linear(player.volume_db)
	return clampf(g * (1.0 - 0.5 * occlusion), 0.0, 1.0)


func _initial_update() -> void:
	if player and player.is_inside_tree():
		update(0.0)
