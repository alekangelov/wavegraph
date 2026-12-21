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
## (WaveGraphReverbZone3D). With WaveGraphRooms and WaveGraphPortals in the
## scene it also sets obstruction (the direct path only), diffraction and
## the path's length through portals, the listener's room and its early
## reflections. Rays come from a global per-frame budget
## (WaveGraphAcoustics), loudest sounds first, and are smoothed.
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
## Rooms and portals: in another room the sound goes through the
## WaveGraphPortals between (path length, diffraction); in the same room a
## blocked direct path is obstruction, not occlusion.
@export var propagation := true
## Early reflections off the WaveGraphRoom the sound and the listener share
## (for the graph's Early Reflections node).
@export var reflections := true
## Weight in the global ray budget (WaveGraphAcoustics): 2 asks twice as
## often as an equally loud sound.
@export_range(0.0, 10.0) var ray_priority := 1.0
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
## Rooms and portals: the direct path's obstruction (0-1), the bend around
## portal edges (0-1 of 180 degrees), the distance the sound travels (the
## path through portals, else the distance), the listener's room, where the
## sound seems to come from, the path's points and the reflection taps.
var obstruction := 0.0
var diffraction := 0.0
var path_distance := 0.0
var listener_room := 0
var apparent_position := Vector3.ZERO
var path_points := PackedVector3Array()
var reflection_taps := 0
## Checks (rays, rooms, path) done so far.
var acoustic_checks := 0

var _target_occlusion := 0.0
var _target_obstruction := 0.0
var _target_diffraction := 0.0
var _target_extra := 0.0 # path distance beyond the straight line
var _extra := 0.0
var _through_portal := false
var _ray_timer := 0.0
var _prev_distance := -1.0
var _source_id := 0
var _reflection_slot := 0

const _P_DISTANCE := &"parameters/_wg_distance"
const _P_AZIMUTH := &"parameters/_wg_azimuth"
const _P_ELEVATION := &"parameters/_wg_elevation"
const _P_APPROACH := &"parameters/_wg_approach"
const _P_OCCLUSION := &"parameters/_wg_occlusion"
const _P_ROOM := &"parameters/_wg_room"
const _P_SOURCE := &"parameters/_wg_source"
const _P_OBSTRUCTION := &"parameters/_wg_obstruction"
const _P_DIFFRACTION := &"parameters/_wg_diffraction"
const _P_PATH := &"parameters/_wg_path_distance"
const _P_LISTENER_ROOM := &"parameters/_wg_listener_room"
const _P_REFLECTIONS := &"parameters/_wg_reflections"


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
	_release_reflections()
	var server := WaveGraphAcoustics.get_server(null)
	if server:
		server.unregister(self)


func _physics_process(delta: float) -> void:
	if player == null or not player.is_inside_tree():
		return
	if not player.playing and not update_when_idle:
		_prev_distance = -1.0 # no approach speed across a silent gap
		_ray_timer = 0.0 # and fresh rays when it starts again
		_release_reflections()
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
	var server := WaveGraphAcoustics.get_server(self)
	if server:
		server.register(self)
	if fresh or delta <= 0.0:
		# A new voice measures at once (the rays come out of the next
		# frame's budget) and starts with the right values, not a fade.
		var rays := acoustic_tick(listener)
		if server:
			server.charge(rays)
		occlusion = _target_occlusion
		obstruction = _target_obstruction
		diffraction = _target_diffraction
		_extra = _target_extra
	elif server == null and _ray_timer <= 0.0:
		acoustic_tick(listener) # outside a scene tree: no scheduler
	if delta > 0.0 and not fresh:
		var k := 1.0 - exp(-delta / maxf(occlusion_smoothing, 0.001))
		occlusion = lerpf(occlusion, _target_occlusion, k)
		obstruction = lerpf(obstruction, _target_obstruction, k)
		diffraction = lerpf(diffraction, _target_diffraction, k)
		_extra = lerpf(_extra, _target_extra, k)
	path_distance = distance + _extra
	if _through_portal:
		# Heard through a portal: it seems to come from the opening.
		var ap := measure(listener, apparent_position)
		azimuth = ap.y
		elevation = ap.z
	else:
		apparent_position = source
	_push()


## True when this emitter's checks are due (WaveGraphAcoustics asks).
func wants_rays() -> bool:
	return player != null and player.is_inside_tree() and (player.playing or update_when_idle) and _ray_timer <= 0.0


## Its place in the ray budget: loudness x ray_priority, growing while it waits.
func ray_priority_now() -> float:
	var overdue := maxf(-_ray_timer, 0.0) * maxf(occlusion_rate_hz, 0.1)
	return maxf(get_caption_loudness(), 0.001) * ray_priority * (1.0 + overdue)


## The most rays one check can cast.
func ray_cost() -> int:
	if occlusion_mask == 0:
		return 0
	return occlusion_rays + (2 if propagation else 0)


## One check: rooms, the path through portals, rays and reflections.
## Returns the rays cast. WaveGraphAcoustics calls it when the budget allows.
func acoustic_tick(listener_transform: Variant = null) -> int:
	_ray_timer = 1.0 / maxf(occlusion_rate_hz, 0.1)
	if player == null or not player.is_inside_tree():
		return 0
	acoustic_checks += 1
	var listener: Transform3D = listener_transform if listener_transform is Transform3D else get_listener_transform()
	var source := player.global_position
	var lis := listener.origin
	var world := player.get_world_3d()
	var src_node: Node = WaveGraphAcoustics.room_node_at(world, source, room_mask) if detect_rooms else null
	var lis_node: Node = WaveGraphAcoustics.room_node_at(world, lis, room_mask) if detect_rooms else null
	room = int(src_node.get("zone")) if src_node else 0
	listener_room = int(lis_node.get("zone")) if lis_node else 0
	_target_occlusion = 0.0
	_target_obstruction = 0.0
	_target_diffraction = 0.0
	_target_extra = 0.0
	_through_portal = false
	path_points = PackedVector3Array()
	var rays := 0
	var blocked := 0.0
	if occlusion_mask != 0:
		blocked = cast_occlusion(source, lis)
		rays += occlusion_rays
	if not propagation:
		_target_occlusion = blocked
	elif room == listener_room:
		# One room: a blocked direct path is obstruction (the sound still
		# fills the room); with no rooms at all it stays occlusion.
		if room != 0:
			_target_obstruction = blocked
		else:
			_target_occlusion = blocked
	elif blocked > 0.0:
		var sp := WaveGraphAcoustics.spatial()
		var server := WaveGraphAcoustics.get_server(self)
		var portals: Array = server.get_portals(self) if server else []
		var path: Dictionary = {}
		if sp and not portals.is_empty():
			path = sp.solve_propagation(portals, room, source, listener_room, lis, WaveGraphAcoustics.max_portals)
		if path.get("found", false) and not (path.points as Array).is_empty():
			var pts: Array = path.points
			var open := 1.0
			for i in (path.portals as PackedInt32Array):
				open *= clampf(float(portals[i].open), 0.0, 1.0)
			_through_portal = true
			for q in pts:
				path_points.append(q)
			apparent_position = path.virtual_position
			_target_extra = maxf(float(path.distance) - source.distance_to(lis), 0.0) * blocked
			_target_diffraction = float(path.diffraction) * blocked
			# A half-open door muffles like partial occlusion.
			_target_occlusion = (1.0 - open) * blocked
			# Obstruction on the legs to and from the openings.
			# (to the openings' centres: a leg to the tight point at an edge
			# would graze the wall's jamb).
			var ids: PackedInt32Array = path.portals
			var legs := 0.0
			if occlusion_mask != 0:
				legs += _ray_blocked(source, portals[ids[0]].center)
				legs += _ray_blocked(portals[ids[ids.size() - 1]].center, lis)
				rays += 2
			_target_obstruction = legs * 0.5 * blocked
		else:
			_target_occlusion = blocked # every way in is closed: through the walls
	_update_reflections(src_node, listener)
	return rays


func _ray_blocked(from: Vector3, to: Vector3) -> float:
	if from.distance_to(to) < 1e-3:
		return 0.0
	var q := PhysicsRayQueryParameters3D.create(from, to, occlusion_mask, _exclude_rids())
	return 0.0 if player.get_world_3d().direct_space_state.intersect_ray(q).is_empty() else 1.0


func _update_reflections(src_node: Node, listener: Transform3D) -> void:
	var taps := PackedFloat32Array()
	var sp := WaveGraphAcoustics.spatial()
	if sp == null:
		return
	if reflections and room != 0 and room == listener_room and src_node and src_node.has_method(&"get_acoustic_box") and bool(src_node.get("reflections")):
		var box: Dictionary = src_node.get_acoustic_box()
		if not box.is_empty():
			taps = sp.image_source(box, player.global_position, listener, float(src_node.get("speed_of_sound")))
	reflection_taps = taps.size() / 5
	if taps.is_empty():
		if _reflection_slot > 0:
			sp.reflections_set(_reflection_slot, taps)
		return
	if _reflection_slot == 0:
		_reflection_slot = sp.reflections_acquire()
	if _reflection_slot > 0:
		sp.reflections_set(_reflection_slot, taps)


func _release_reflections() -> void:
	if _reflection_slot > 0:
		var sp := WaveGraphAcoustics.spatial()
		if sp:
			sp.reflections_release(_reflection_slot)
		_reflection_slot = 0
		reflection_taps = 0


func _push() -> void:
	player.set(_P_DISTANCE, distance)
	player.set(_P_AZIMUTH, azimuth)
	player.set(_P_ELEVATION, elevation)
	player.set(_P_APPROACH, approach_speed)
	player.set(_P_OCCLUSION, occlusion)
	player.set(_P_ROOM, room)
	player.set(_P_SOURCE, _source_id)
	player.set(_P_OBSTRUCTION, obstruction)
	player.set(_P_DIFFRACTION, diffraction)
	player.set(_P_PATH, path_distance)
	player.set(_P_LISTENER_ROOM, listener_room)
	player.set(_P_REFLECTIONS, _reflection_slot)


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
	return WaveGraphAcoustics.room_at(player.get_world_3d(), point, room_mask)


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
	return clampf(g * (1.0 - 0.5 * occlusion) * (1.0 - 0.3 * obstruction), 0.0, 1.0)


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
