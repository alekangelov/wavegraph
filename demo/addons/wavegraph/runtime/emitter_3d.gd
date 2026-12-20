# SPDX-License-Identifier: Apache-2.0
class_name WaveGraphEmitter3D
extends Node
## Tells a WaveGraph where its sound is in the 3D world. Add it as a child of
## an AudioStreamPlayer3D whose stream is a WaveGraph with a Spatial Info (or
## Caption) node. Every physics frame while the player plays, it measures the
## sound against the listener (the current AudioListener3D, else the camera)
## and sets the player's hidden parameters: distance (m), azimuth (degrees, 0
## ahead, + right), elevation, approach speed (m/s, + closer), occlusion
## (0-1, from rays towards the listener) and the reverb zone it's in
## (WaveGraphReverbZone3D). Rays and zone lookups are rate-limited.
##
## A child node rather than a player subclass: it works with players you
## already have (and their scripts), in scenes and prefabs, without
## replacing a node type.

## The player to drive. Empty: the parent.
@export var player: AudioStreamPlayer3D
## Measure against this node instead of the active listener or camera.
@export var listener_override: Node3D
@export_group("Occlusion")
## Physics layers that block sound (walls, doors). 0 turns occlusion off.
@export_flags_3d_physics var occlusion_mask := 1
## Rays per check: 1 is a hard line of sight; up to 5 (centre plus four
## around the source) gives soft occlusion at edges.
@export_range(1, 5) var occlusion_rays := 5
## How far apart the rays start, in metres around the source.
@export var occlusion_spread := 0.4
## Ray checks per second.
@export_range(1.0, 60.0) var occlusion_rate_hz := 15.0
## Time constant for occlusion changes, in seconds.
@export var occlusion_smoothing := 0.12
@export_group("Rooms")
## Look up the WaveGraphReverbZone3D the sound is in.
@export var detect_rooms := true
## Physics layers searched for zones.
@export_flags_3d_physics var room_mask := 0xFFFFFFFF
@export_group("")
## Keep measuring while the player is silent (normally skipped to save CPU).
@export var update_when_idle := false
## Register with WaveGraphCaptions so captions from this sound carry its
## direction, loudness and this node as their source.
@export var caption_source := true

## The latest measurements (also readable from game code).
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

const _P_DISTANCE := &"parameters/_wg_distance"
const _P_AZIMUTH := &"parameters/_wg_azimuth"
const _P_ELEVATION := &"parameters/_wg_elevation"
const _P_APPROACH := &"parameters/_wg_approach"
const _P_OCCLUSION := &"parameters/_wg_occlusion"
const _P_ROOM := &"parameters/_wg_room"
const _P_SOURCE := &"parameters/_wg_source"


## Captions follow the node in and out of the tree (reparenting included).
func _enter_tree() -> void:
	if caption_source and _source_id == 0 and Engine.has_singleton("WaveGraphCaptions"):
		_source_id = Engine.get_singleton("WaveGraphCaptions").register_source(self)


func _ready() -> void:
	if player == null:
		player = get_parent() as AudioStreamPlayer3D
	if player == null:
		push_warning("WaveGraphEmitter3D: add it as a child of an AudioStreamPlayer3D, or set player.")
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
		_prev_distance = -1.0 # no approach speed across a silent gap
		_ray_timer = 0.0 # and fresh rays when it starts again
		return
	update(delta)


## Measures and pushes everything now. Call it right before play() so a new
## voice starts with the right values (a delta of 0 keeps the approach speed).
func update(delta := 0.0) -> void:
	var listener := get_listener_transform()
	var source := player.global_position
	var fresh := _prev_distance < 0.0
	var rel := measure(listener, source)
	distance = rel.x
	azimuth = rel.y
	elevation = rel.z
	if delta > 0.0:
		if _prev_distance >= 0.0:
			var raw := (_prev_distance - distance) / delta
			approach_speed = lerpf(approach_speed, raw, 1.0 - exp(-delta / 0.06))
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
			occlusion = _target_occlusion # a new voice starts with the right value, not a fade
	if delta > 0.0 and not fresh:
		occlusion = lerpf(occlusion, _target_occlusion, 1.0 - exp(-delta / maxf(occlusion_smoothing, 0.001)))
	_push()


func _push() -> void:
	player.set(_P_DISTANCE, distance)
	player.set(_P_AZIMUTH, azimuth)
	player.set(_P_ELEVATION, elevation)
	player.set(_P_APPROACH, approach_speed)
	player.set(_P_OCCLUSION, occlusion)
	player.set(_P_ROOM, room)
	player.set(_P_SOURCE, _source_id)


## The listener: override, current AudioListener3D, else the current camera.
func get_listener_transform() -> Transform3D:
	if listener_override:
		return listener_override.global_transform
	var vp := player.get_viewport() if player else get_viewport()
	var l := vp.get_audio_listener_3d()
	if l:
		return l.global_transform
	var cam := vp.get_camera_3d()
	if cam:
		return cam.global_transform
	return Transform3D()


## The node get_listener_transform() measures from (null: none).
func get_listener_node() -> Node3D:
	if listener_override:
		return listener_override
	var vp := player.get_viewport() if player else get_viewport()
	if vp.get_audio_listener_3d():
		return vp.get_audio_listener_3d()
	return vp.get_camera_3d()


## Listener-relative (distance m, azimuth degrees, elevation degrees).
## Azimuth 0 is straight ahead (-Z), positive to the right, ±180 behind.
static func measure(listener: Transform3D, source: Vector3) -> Vector3:
	var local := listener.basis.orthonormalized().inverse() * (source - listener.origin)
	var d := local.length()
	if d < 1e-6:
		return Vector3.ZERO
	var az := rad_to_deg(atan2(local.x, -local.z))
	var el := rad_to_deg(atan2(local.y, Vector2(local.x, local.z).length()))
	return Vector3(d, az, el)


## Share of rays from the source to the listener that something blocks (0-1).
func cast_occlusion(source: Vector3, listener: Vector3) -> float:
	if occlusion_mask == 0 or occlusion_rays <= 0:
		return 0.0
	var space := player.get_world_3d().direct_space_state
	var dir := listener - source
	if dir.length() < 1e-3:
		return 0.0
	var u := dir.cross(Vector3.UP)
	if u.length() < 1e-4:
		u = dir.cross(Vector3.RIGHT)
	u = u.normalized() * occlusion_spread
	var v := dir.cross(u).normalized() * occlusion_spread
	var starts := [Vector3.ZERO, u, -u, v, -v]
	var exclude := _exclude_rids()
	var hits := 0
	for i in occlusion_rays:
		var q := PhysicsRayQueryParameters3D.create(source + starts[i], listener, occlusion_mask, exclude)
		if not space.intersect_ray(q).is_empty():
			hits += 1
	return float(hits) / float(occlusion_rays)


## The zone index of the highest-priority reverb zone at a point (0: none).
func find_room(point: Vector3) -> int:
	var q := PhysicsPointQueryParameters3D.new()
	q.position = point
	q.collide_with_areas = true
	q.collide_with_bodies = false
	q.collision_mask = room_mask
	var best := 0
	var best_priority := -INF
	for hit: Dictionary in player.get_world_3d().direct_space_state.intersect_point(q, 16):
		var c: Object = hit.collider
		if c is Node and (c as Node).is_in_group(&"wavegraph_reverb_zones") and float(c.get("priority")) > best_priority:
			best_priority = float(c.get("priority"))
			best = int(c.get("zone"))
	return best


## How loud this sound is at the listener (0-1), for captions: the player's
## distance attenuation and volume, muffled by occlusion.
func get_caption_loudness() -> float:
	if player == null:
		return 1.0
	if player.max_distance > 0.0 and distance > player.max_distance:
		return 0.0
	var unit := maxf(player.unit_size, 0.001)
	var d := maxf(distance, 0.001)
	var g := 1.0
	match player.attenuation_model:
		AudioStreamPlayer3D.ATTENUATION_INVERSE_DISTANCE:
			g = unit / d
		AudioStreamPlayer3D.ATTENUATION_INVERSE_SQUARE_DISTANCE:
			g = pow(unit / d, 2.0)
		AudioStreamPlayer3D.ATTENUATION_LOGARITHMIC:
			g = db_to_linear(-20.0 * log(d / unit + 1e-6) / log(10.0))
	g = minf(g, db_to_linear(player.max_db)) * db_to_linear(player.volume_db)
	return clampf(g * (1.0 - 0.5 * occlusion), 0.0, 1.0)


func _exclude_rids() -> Array[RID]:
	# The sound's own body and the listener's body don't block it: the node the
	# listener transform comes from (an AudioListener3D under the player's
	# body, not necessarily the camera).
	var out: Array[RID] = []
	for start: Node in [player, get_listener_node()]:
		var n := start
		while n:
			if n is CollisionObject3D:
				out.append((n as CollisionObject3D).get_rid())
				break
			n = n.get_parent()
	return out


func _initial_update() -> void:
	if player and player.is_inside_tree():
		update(0.0)
