# SPDX-License-Identifier: Apache-2.0
extends Node3D
## Rooms and portals: a machine hums in room A; the listener walks from room
## B through the doorway into room A and back, and the door swings shut and
## open. The machine's graph is Oscillator -> Propagation (path length,
## diffraction round the door frame, occlusion through the closed door,
## obstruction) -> Early Reflections (off room A's walls) -> Output.
## Connect WaveGraph Studio (Live › Connect) and open Spatial › Rooms to see
## the path, the door and the ray budget live.

@onready var listener: Camera3D = $Listener
@onready var door: WaveGraphPortal = $Door
@onready var hum: AudioStreamPlayer3D = $Hum

var _t := 0.0


func _ready() -> void:
	hum.stream = make_graph()
	hum.play()


## Oscillator -> Propagation -> Early Reflections -> Output.
static func make_graph() -> WaveGraph:
	var g := WaveGraph.new()
	var play := g.add_node("on_play", Vector2(0, 0))
	var osc := g.add_node("oscillator", Vector2(200, 0))
	g.set_node_property(osc, "frequency", 110.0)
	g.set_node_property(osc, "level", 0.3)
	var prop := g.add_node("propagation", Vector2(400, 0))
	var refl := g.add_node("early_reflections", Vector2(600, 0))
	var out := g.add_node("output", Vector2(800, 0))
	g.connect_pins(play, "fire", osc, "play")
	g.connect_pins(osc, "audio", prop, "audio")
	g.connect_pins(prop, "audio", refl, "audio")
	g.connect_pins(refl, "audio", out, "audio")
	g.compile()
	return g


func _physics_process(delta: float) -> void:
	_t += delta
	# The listener walks between room B (x 9) and room A (x 1) through the door.
	var s := 0.5 + 0.5 * sin(_t * 0.25)
	listener.position = Vector3(lerpf(9.0, 1.0, s), 0.0, lerpf(-3.0, 0.0, clampf(1.0 - absf(s - 0.5) / 0.15, 0.0, 1.0)))
	# The door closes for a few seconds every half minute.
	door.open = 0.0 if fmod(_t, 30.0) > 24.0 else 1.0
