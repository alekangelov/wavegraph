# Engine example

Two loops (low and high) that follow **RPM** (0–1) continuously:

- Both loops rise in pitch with RPM (low: −4 to +14 semitones; high: −14 to +4).
- The mix moves from the low loop to the high one between RPM 0.35 and 0.8.
- Loudness rises with RPM.

RPM changes are smoothed over 150 ms and glide inside each block, so dragging the slider never restarts a loop or clicks.

What you should hear: a low idle that climbs smoothly into a brighter, higher whine as you raise RPM. It plays until you stop it.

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
```

The sounds in `sounds/` are synthesized by `tools/make_example_sounds.py` and are CC0. Replace them with your own recordings: select the Random Clip node and drop new files onto its clip set.
