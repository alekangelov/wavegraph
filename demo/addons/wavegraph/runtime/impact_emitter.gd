# SPDX-License-Identifier: Apache-2.0
class_name WaveGraphImpactEmitter
extends Node
## Makes a RigidBody3D or RigidBody2D sound right when it hits things, with
## no code. Add it as a child of the body, next to an audio player whose
## stream is a WaveGraph with an Impact node (see examples/world). On each new
## contact it takes the speed along the contact normal (relative to the other
## body, from the velocity just before the hit), and when it's above
## min_speed and outside the cooldown it sets the player's impact_speed,
## impact_mass and impact_material parameters and plays a voice (or fires
## trigger_input in the playing voice). The graph's Impact node then decides
## loudness, clip set and its own threshold.

signal impact(speed: float, mass: float, other: Node)

## AudioStreamPlayer, AudioStreamPlayer2D or AudioStreamPlayer3D. Empty: the
## first audio player among the body's children.
@export var player: Node
## Surface material: the index the Impact node's Material input receives.
@export_enum("Wood", "Metal", "Stone", "Glass", "Flesh", "Dirt") var material := 0
## Slower contacts (m/s along the normal) are ignored before reaching the graph.
@export var min_speed := 0.3
## Contacts within this time of the last impact are ignored (physics jitter).
@export var cooldown_ms := 80.0
## Mass in kg sent to the graph. 0: the body's mass.
@export var mass_override := 0.0
## 2D only: pixels in one metre.
@export var pixels_per_meter := 100.0
## Parameter names on the player (the graph's inputs).
@export var speed_parameter := "impact_speed"
@export var mass_parameter := "impact_mass"
@export var material_parameter := "impact_material"
## When set, a playing voice gets this trigger input fired instead of a new
## voice starting (for graphs that hold one voice with Output Hold).
@export var trigger_input := ""

var body: Node
var _last_velocity: Variant = null
var _last_impact_ms := -1000000.0

## Every impact emitter's body velocity before the current physics step,
## keyed by body instance id: [physics frame, velocity]. Another emitter's
## body is read from here, since by the time body_entered arrives its own
## linear_velocity is already the velocity after the hit.
static var _pre_step := {}


func _ready() -> void:
	body = get_parent()
	if not (body is RigidBody3D or body is RigidBody2D):
		push_warning("WaveGraphImpactEmitter: add it as a child of a RigidBody3D or RigidBody2D.")
		return
	body.contact_monitor = true
	body.max_contacts_reported = maxi(body.max_contacts_reported, 4)
	body.body_entered.connect(_on_body_entered)
	if player == null:
		for c in body.get_children():
			if c is AudioStreamPlayer or c is AudioStreamPlayer2D or c is AudioStreamPlayer3D:
				player = c
				break
	if player and int(player.get("max_polyphony")) < 4:
		player.set("max_polyphony", 4) # let impacts overlap instead of cutting each other


func _physics_process(_delta: float) -> void:
	# Runs before the physics step: this is the velocity going into a hit.
	if body is RigidBody3D or body is RigidBody2D:
		_last_velocity = body.linear_velocity
		_pre_step[body.get_instance_id()] = [Engine.get_physics_frames(), body.linear_velocity]


func _exit_tree() -> void:
	if body:
		_pre_step.erase(body.get_instance_id())


## The other body's velocity going into the hit (not after it).
func _other_velocity(other: Node, zero: Variant) -> Variant:
	if other == null:
		return zero
	# Another impact emitter's body: its cached pre-step velocity.
	var cached: Variant = _pre_step.get(other.get_instance_id())
	if cached != null and int(cached[0]) >= Engine.get_physics_frames() - 1:
		return cached[1]
	if other is RigidBody3D or other is RigidBody2D:
		# Its velocity after the step with this hit taken back out: momentum is
		# shared, so it got the opposite of the change in our own velocity.
		# Read from the physics server: the other node's linear_velocity may
		# not be synced yet when our body_entered arrives (sync order).
		var v: Variant = _server_velocity(other)
		if _last_velocity != null and float(other.mass) > 0.0:
			v = v + (_server_velocity(body) - _last_velocity) * (float(body.mass) / float(other.mass))
		return v
	if other is CharacterBody3D or other is CharacterBody2D:
		return other.velocity
	# AnimatableBody / StaticBody: the physics server knows how far a moved
	# kinematic body went this step; a conveyor's constant velocity else.
	if other is CollisionObject3D:
		var st := PhysicsServer3D.body_get_direct_state((other as CollisionObject3D).get_rid())
		if st and st.linear_velocity != Vector3.ZERO:
			return st.linear_velocity
	elif other is CollisionObject2D:
		var st2 := PhysicsServer2D.body_get_direct_state((other as CollisionObject2D).get_rid())
		if st2 and st2.linear_velocity != Vector2.ZERO:
			return st2.linear_velocity
	if "constant_linear_velocity" in other:
		return other.constant_linear_velocity
	return zero


## A rigid body's velocity after the current step, from the physics server.
static func _server_velocity(b: Node) -> Variant:
	if b is RigidBody3D:
		var st := PhysicsServer3D.body_get_direct_state((b as RigidBody3D).get_rid())
		return st.linear_velocity if st else b.linear_velocity
	var st2 := PhysicsServer2D.body_get_direct_state((b as RigidBody2D).get_rid())
	return st2.linear_velocity if st2 else b.linear_velocity


func _on_body_entered(other: Node) -> void:
	var v: Variant = _last_velocity if _last_velocity != null else body.linear_velocity
	var other_v: Variant = _other_velocity(other, v * 0.0)
	var rel: Variant = v - other_v
	var speed: float = rel.length()
	# Prefer the speed along the contact normal: sliding along a floor isn't a hit.
	if body is RigidBody3D:
		var state := PhysicsServer3D.body_get_direct_state(body.get_rid())
		if state:
			for i in state.get_contact_count():
				if state.get_contact_collider_object(i) == other:
					speed = absf((rel as Vector3).dot(state.get_contact_local_normal(i)))
					break
	else:
		var state2 := PhysicsServer2D.body_get_direct_state(body.get_rid())
		if state2:
			for i in state2.get_contact_count():
				if state2.get_contact_collider_object(i) == other:
					speed = absf((rel as Vector2).dot(state2.get_contact_local_normal(i)))
					break
		speed /= maxf(pixels_per_meter, 1e-6)
	fire_impact(speed, other)


## Sends one impact to the graph (also callable from your own code). Returns
## false when it was below min_speed or inside the cooldown.
func fire_impact(speed: float, other: Node = null) -> bool:
	var now := Time.get_ticks_usec() / 1000.0
	if speed < min_speed or now - _last_impact_ms < cooldown_ms or player == null:
		return false
	_last_impact_ms = now
	var mass := mass_override
	if mass <= 0.0 and body and "mass" in body:
		mass = body.mass
	player.set("parameters/" + speed_parameter, speed)
	player.set("parameters/" + mass_parameter, mass)
	player.set("parameters/" + material_parameter, material)
	for c in player.get_children():
		if c is WaveGraphEmitter3D or c is WaveGraphEmitter2D: # start the voice at the right position
			c.update(0.0)
	if trigger_input != "" and player.playing:
		var pb: Object = player.get_stream_playback()
		if pb and pb.has_method("fire"):
			pb.fire(trigger_input)
	else:
		player.play()
	impact.emit(speed, mass, other)
	return true
