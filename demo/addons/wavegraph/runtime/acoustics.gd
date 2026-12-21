# SPDX-License-Identifier: Apache-2.0
class_name WaveGraphAcoustics
extends Node
## The acoustics scheduler: one per game, made by the first
## WaveGraphEmitter3D that needs it (under the scene tree's root). Every
## physics frame, before the emitters run, it hands out a global budget of
## physics rays: emitters whose checks are due ask for rays, the loudest
## (and longest-waiting) first, and those that don't fit wait for a later
## frame while their values keep smoothing. A granted emitter finds its room
## and the listener's, solves the path through WaveGraphPortals, casts its
## occlusion and obstruction rays and updates its early reflections.
##
## While WaveGraph Studio's Rooms view watches the game over Live Link, it
## also publishes rooms, portals, emitters and their paths about ten times
## a second (WaveGraphSpatial.set_live_snapshot).

## Physics rays per physics frame for every emitter together.
static var rays_per_frame := 64
## Portals a path may pass through (1-8).
static var max_portals := 4

## Sounds posted through WaveGraphServer on 3D nodes get occlusion from the
## same budget, after the emitters: rays from the node (and around it) to the
## listener on these physics layers, the fraction blocked smoothed into the
## object's _wg_occlusion (the voice mixer's audibility counts it too).
## Only while the scene has rooms or reverb zones. 0 turns it off.
static var server_occlusion_mask := 1
static var server_occlusion_rays := 3
static var server_occlusion_spread := 0.4
static var server_occlusion_rate_hz := 10.0
static var server_occlusion_smoothing := 0.12

static var _server: WaveGraphAcoustics

## The last frame's numbers: rays cast by scheduled checks, emitters that
## waited, emitters registered.
var rays_last_frame := 0
var deferred_last_frame := 0
var emitters_last_frame := 0
## Totals since the start: frames, scheduled rays, the most rays any frame
## used, rays from checks outside the schedule (a voice starting measures at
## once; those rays are taken from the next frame's budget).
var frames := 0
var rays_total := 0
var rays_max_frame := 0
var rays_immediate := 0
## WaveGraphServer objects: rays cast for them last frame, objects tracked.
var server_rays_last_frame := 0
var server_objects_last_frame := 0

var _server_objects := {} # instance id -> {"timer", "occlusion", "target"}

var _emitters: Array[Node] = []
var _debt := 0
var _portals: Array = []
var _portals_frame := -1
var _snapshot_timer := 0.0


## The scheduler, made on first use (null outside a scene tree).
static func get_server(from: Node) -> WaveGraphAcoustics:
	if is_instance_valid(_server):
		return _server
	if from == null or not from.is_inside_tree():
		return null
	_server = WaveGraphAcoustics.new()
	_server.name = "WaveGraphAcoustics"
	from.get_tree().root.add_child.call_deferred(_server)
	return _server


static func spatial() -> Object:
	return Engine.get_singleton(&"WaveGraphSpatial") if Engine.has_singleton(&"WaveGraphSpatial") else null


## The reverb zone / room node with the highest Area priority at a point.
static func room_node_at(world: World3D, point: Vector3, mask: int = 0xFFFFFFFF) -> Node:
	if world == null:
		return null
	var q := PhysicsPointQueryParameters3D.new()
	q.position = point
	q.collide_with_areas = true
	q.collide_with_bodies = false
	q.collision_mask = mask
	var best: Node = null
	var best_priority := -INF
	for hit: Dictionary in world.direct_space_state.intersect_point(q, 16):
		var c: Object = hit.collider
		if c is Node and (c as Node).is_in_group(&"wavegraph_reverb_zones") and float(c.get("priority")) > best_priority:
			best_priority = float(c.get("priority"))
			best = c as Node
	return best


## The zone index at a point (0: outside every room).
static func room_at(world: World3D, point: Vector3, mask: int = 0xFFFFFFFF) -> int:
	var n := room_node_at(world, point, mask)
	return int(n.get("zone")) if n else 0


func _init() -> void:
	process_physics_priority = -1000 # before every emitter
	process_mode = Node.PROCESS_MODE_ALWAYS


func register(emitter: Node) -> void:
	if not _emitters.has(emitter):
		_emitters.append(emitter)


func unregister(emitter: Node) -> void:
	_emitters.erase(emitter)


## Rays a check outside the schedule cast: taken from the next frame.
func charge(rays: int) -> void:
	_debt += rays
	rays_immediate += rays


## Every portal in the tree, described for WaveGraphSpatial (once per frame).
## from: any node in the tree, for the first frame before this one is added.
func get_portals(from: Node = null) -> Array:
	var tree := get_tree() if is_inside_tree() else (from.get_tree() if from and from.is_inside_tree() else null)
	if tree == null:
		return []
	var f := Engine.get_physics_frames()
	if f != _portals_frame:
		_portals_frame = f
		_portals = []
		for p in tree.get_nodes_in_group(&"wavegraph_portals"):
			if p.has_method(&"describe") and (p as Node).is_inside_tree():
				_portals.append(p.describe())
	return _portals


func _physics_process(delta: float) -> void:
	step()
	_snapshot_timer -= delta
	var sp := spatial()
	if sp and sp.is_live_watched() and _snapshot_timer <= 0.0:
		_snapshot_timer = 0.1
		sp.set_live_snapshot(snapshot())


## One scheduling round (the physics frame calls it; tests may too).
func step() -> void:
	frames += 1
	var budget := maxi(rays_per_frame - _debt, 0)
	_debt = maxi(_debt - rays_per_frame, 0)
	var due: Array = []
	var alive: Array[Node] = []
	for e in _emitters:
		if not is_instance_valid(e) or not e.is_inside_tree():
			continue
		alive.append(e)
		if e.wants_rays():
			due.append([e.ray_priority_now(), e.get_instance_id(), e])
	_emitters = alive
	emitters_last_frame = alive.size()
	# Loudest first; equal priorities by age of the node (deterministic).
	due.sort_custom(func(a: Array, b: Array) -> bool: return a[0] > b[0] or (a[0] == b[0] and a[1] < b[1]))
	var used := 0
	var waited := 0
	for item in due:
		var e: Node = item[2]
		var cost: int = e.ray_cost()
		if used + cost > budget:
			waited += 1
			continue
		used += e.acoustic_tick()
	var server_used := _step_server(budget - used)
	used += server_used
	rays_last_frame = used
	deferred_last_frame = waited
	rays_total += used
	rays_max_frame = maxi(rays_max_frame, used)


## Occlusion for sounds posted on 3D nodes through WaveGraphServer. Returns
## the rays it cast (at most p_budget).
func _step_server(p_budget: int) -> int:
	server_rays_last_frame = 0
	server_objects_last_frame = 0
	if server_occlusion_mask == 0 or server_occlusion_rays <= 0 or not ClassDB.class_exists(&"WaveGraphServer"):
		return 0
	if not is_inside_tree() or get_tree().get_nodes_in_group(&"wavegraph_reverb_zones").is_empty():
		return 0
	var nodes: Array = WaveGraphServer.get_nodes()
	var listener := _server_listener()
	if listener == null:
		return 0
	var lpos := listener.global_position
	var delta := get_physics_process_delta_time()
	var k := 1.0 - exp(-delta / maxf(server_occlusion_smoothing, 0.001))
	var due: Array = []
	var seen := {}
	for n in nodes:
		var n3 := n as Node3D
		if n3 == null or not n3.is_inside_tree():
			continue
		var id := n3.get_instance_id()
		seen[id] = true
		var st: Dictionary = _server_objects.get(id, {"timer": 0.0, "occlusion": 0.0, "target": 0.0, "new": true})
		st.timer = float(st.timer) - delta
		if float(st.timer) <= 0.0:
			# Louder (closer) objects first; longer overdue first among equals.
			var d := n3.global_position.distance_to(lpos)
			due.append([1.0 / maxf(d, 0.5) + maxf(-float(st.timer), 0.0), id, n3])
		_server_objects[id] = st
	for id in _server_objects.keys():
		if not seen.has(id):
			_server_objects.erase(id)
	due.sort_custom(func(a: Array, b: Array) -> bool: return a[0] > b[0] or (a[0] == b[0] and a[1] < b[1]))
	var used := 0
	for item in due:
		if used + server_occlusion_rays > p_budget:
			break
		var n3: Node3D = item[2]
		var st: Dictionary = _server_objects[item[1]]
		st.target = _server_cast(n3, lpos)
		st.timer = 1.0 / maxf(server_occlusion_rate_hz, 0.1)
		if bool(st.get("new", false)):
			st.occlusion = st.target # the first measurement lands at once
			st.erase("new")
		used += server_occlusion_rays
	for id in _server_objects:
		var st: Dictionary = _server_objects[id]
		if st.has("new"):
			continue
		var before := float(st.occlusion)
		st.occlusion = lerpf(before, float(st.target), k)
		if absf(float(st.occlusion) - float(st.target)) < 0.001:
			st.occlusion = st.target
		var node := instance_from_id(id) as Node
		if node:
			WaveGraphServer.set_parameter(node, "_wg_occlusion", float(st.occlusion))
	server_rays_last_frame = used
	server_objects_last_frame = _server_objects.size()
	return used


## The occlusion WaveGraphServer is using for a node (0 when not tracked).
func get_server_occlusion(node: Node) -> float:
	var st: Dictionary = _server_objects.get(node.get_instance_id(), {})
	return float(st.get("occlusion", 0.0))


func _server_listener() -> Node3D:
	var l := WaveGraphServer.get_listener() as Node3D
	if l and l.is_inside_tree():
		return l
	var vp := get_viewport()
	return vp.get_camera_3d() if vp else null


func _server_cast(node: Node3D, listener: Vector3) -> float:
	var space := node.get_world_3d().direct_space_state
	var source := node.global_position
	var dir := listener - source
	if dir.length() < 1e-3:
		return 0.0
	var u := dir.cross(Vector3.UP)
	if u.length() < 1e-4:
		u = dir.cross(Vector3.RIGHT)
	u = u.normalized() * server_occlusion_spread
	var v := dir.cross(u).normalized() * server_occlusion_spread
	var starts := [Vector3.ZERO, u, -u, v, -v]
	var exclude: Array[RID] = []
	if node is CollisionObject3D:
		exclude.append((node as CollisionObject3D).get_rid())
	var hits := 0
	var count := mini(server_occlusion_rays, starts.size())
	for i in count:
		var q := PhysicsRayQueryParameters3D.create(source + starts[i], listener, server_occlusion_mask, exclude)
		if not space.intersect_ray(q).is_empty():
			hits += 1
	return float(hits) / float(count)


## Rooms, portals, emitters and their paths, for Live Link (arrays, no
## engine types: it travels as JSON).
func snapshot() -> Dictionary:
	var rooms: Array = []
	for r in get_tree().get_nodes_in_group(&"wavegraph_reverb_zones"):
		var n := r as Node3D
		if n == null or not n.is_inside_tree():
			continue
		var label := String(n.get("zone_name")) if String(n.get("zone_name")) != "" else String(n.name)
		var entry := {"name": label, "zone": int(n.get("zone")), "reflections": bool(n.get("reflections")) if "reflections" in n else false}
		for c in n.get_children():
			var cs := c as CollisionShape3D
			if cs and cs.shape is BoxShape3D:
				var t := cs.global_transform
				var s: Vector3 = (cs.shape as BoxShape3D).size * t.basis.get_scale()
				entry["center"] = _v(t.origin)
				entry["size"] = _v(s)
				entry["yaw"] = rad_to_deg(t.basis.get_euler().y)
				break
		rooms.append(entry)
	var portals: Array = []
	for p in get_portals():
		var d: Dictionary = p
		var right: Vector3 = d.right
		portals.append({"name": String(d.name), "center": _v(d.center), "right": _v(right), "width": d.size.x, "height": d.size.y, "rooms": [d.rooms.x, d.rooms.y], "open": d.open})
	var emitters: Array = []
	var listener: Dictionary = {}
	for e in _emitters:
		if not is_instance_valid(e) or not e.is_inside_tree() or e.player == null:
			continue
		if listener.is_empty():
			var lt: Transform3D = e.get_listener_transform()
			listener = {"position": _v(lt.origin), "forward": _v(-lt.basis.z)}
		var path: Array = []
		for q in e.path_points:
			path.append(_v(q))
		emitters.append({
			"name": String(e.player.name), "position": _v(e.player.global_position), "playing": e.player.playing,
			"room": e.room, "listener_room": e.listener_room, "distance": e.distance, "path_distance": e.path_distance,
			"occlusion": e.occlusion, "obstruction": e.obstruction, "diffraction": e.diffraction,
			"apparent": _v(e.apparent_position), "path": path, "reflections": e.reflection_taps,
		})
	return {
		"time": Time.get_ticks_msec() * 0.001,
		"listener": listener,
		"rooms": rooms,
		"portals": portals,
		"emitters": emitters,
		"budget": {"rays_per_frame": rays_per_frame, "used": rays_last_frame, "deferred": deferred_last_frame, "emitters": emitters_last_frame, "max": rays_max_frame},
	}


static func _v(v: Vector3) -> Array:
	return [snappedf(v.x, 0.001), snappedf(v.y, 0.001), snappedf(v.z, 0.001)]
