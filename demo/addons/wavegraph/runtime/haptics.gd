# SPDX-License-Identifier: Apache-2.0
class_name WaveGraphHaptics
extends Node
## Drives a game controller's vibration from sound. Graphs send audio to an
## Output Port node named [member port]; every frame this node reads the
## port's analysis (WaveGraph.get_haptics: the low band for the strong motor,
## the mid band for the weak one) and calls Input.start_joy_vibration.
## Nothing vibrates while no voice feeds the port.

## The Output Port name the graphs send to.
@export var port := "haptics"
## The joypad (Input.get_connected_joypads()).
@export var device := 0
## Strength multiplier (the analysis is the band's amplitude, 0-1).
@export_range(0.0, 8.0, 0.01) var gain := 2.0
## Below this strength both motors stop.
@export_range(0.0, 1.0, 0.001) var threshold := 0.02
## Seconds each vibration call lasts; refreshed every frame while sound plays.
@export_range(0.02, 1.0, 0.01) var duration := 0.1
## Turn off to read the values (signal, last_*) without vibrating a controller.
@export var vibrate := true

## The strengths and frequency sent last frame.
var last_strong := 0.0
var last_weak := 0.0
var last_frequency := 0.0
var _on := false
var _stale := 0.0

## Every frame the port had sound: strong and weak are 0-1 after gain.
signal haptics(strong: float, weak: float, frequency: float)

## Seconds a reading is kept when no audio callback ran since the last frame
## (frames can come faster than the audio callbacks).
@export_range(0.0, 0.5, 0.01) var hold := 0.1


func _process(delta: float) -> void:
	poll(delta)


## Reads the port once and drives the controller. Called every frame.
func poll(delta := 0.0) -> void:
	var h: Dictionary = WaveGraph.get_haptics(port)
	if h.active:
		_stale = 0.0
		last_strong = clampf(float(h.strong) * gain, 0.0, 1.0)
		last_weak = clampf(float(h.weak) * gain, 0.0, 1.0)
		last_frequency = float(h.frequency)
	else:
		_stale += delta
		if _stale >= hold:
			last_strong = 0.0
			last_weak = 0.0
			last_frequency = 0.0
	if last_strong < threshold and last_weak < threshold:
		if _on and vibrate:
			Input.stop_joy_vibration(device)
		_on = false
		return
	_on = true
	haptics.emit(last_strong, last_weak, last_frequency)
	if vibrate:
		Input.start_joy_vibration(device, last_weak, last_strong, duration)


func _exit_tree() -> void:
	if _on and vibrate:
		Input.stop_joy_vibration(device)
	_on = false
