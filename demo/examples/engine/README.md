# Engine example

A car engine that follows **RPM** (0-1) and **Load** (0-1) continuously:

- Three recorded engine loops (idle, mid, high) and a valve-train chatter loop, each re-pitched along its own RPM curve and crossfaded so one hands over to the next (idle below 0.5, mid around 0.5, high above 0.75).
- A firing-rate layer (two saws and a sine at 30-128 Hz, low-passed) under the recordings, so the engine's pitch always reads clearly.
- **Load** opens a low-pass on the loops (more bite on the throttle), drives a distortion harder and raises the level; RPM raises it too. A compressor and limiter keep it even.

RPM changes are smoothed over 150 ms and glide inside each block, so dragging the slider never restarts a loop or clicks.

What you should hear: a rumbling idle that climbs into a hard-revving engine as RPM rises, growling more under load. It plays until you stop it.

## Try it

Run the demo project and choose **Engine** in the examples menu, or open `examples/engine/engine.tscn` and press F6. Open `engine.wavegraph` to see and edit the graph.

## Use it in your game

Assign `engine.wavegraph` to an `AudioStreamPlayer` (or `AudioStreamPlayer2D`/`3D`), then drive it from code:

```gdscript
@onready var engine: AudioStreamPlayer3D = $Car/Engine   # stream = engine.wavegraph

func _ready() -> void:
	engine.play()

func _physics_process(_delta: float) -> void:
	engine.set("parameters/rpm", clampf(car.rpm / car.max_rpm, 0.0, 1.0))
	engine.set("parameters/load", car.throttle)
```

The clips in `sounds/` are CC0 recordings (Kenney and OpenGameArt; every file's source and processing is in [CREDITS.md](../../CREDITS.md)). Replace them with your own: select a Random Clip node and drop new files onto its clip set.
