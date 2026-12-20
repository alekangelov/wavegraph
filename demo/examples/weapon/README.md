# Weapon example

A gunshot built from three layers that keep exact timing:

- **Crack** (one of three transients, re-pitched up to ±0.7 semitones each shot)
- **Body** 12 ms later (a low thump; shares the crack's pitch offset)
- **Tail** 40 ms later (a long decay)

**Distance** (0 = close, 1 = far) is captured when each shot starts: far shots have less crack, more tail, and a duller tone (a low-pass from 12 kHz down to 2.5 kHz).

What you should hear: sharp, punchy shots up close; muffled, roomier ones far away. Rapid fire overlaps without cutting earlier shots short (Max Polyphony 8).

## Try it

Run the demo project and choose **Weapon** in the examples menu, or open `examples/weapon/weapon.tscn` and press F6. Open `weapon.wavegraph` to see and edit the graph.

## Use it in your game

Assign `weapon.wavegraph` to an `AudioStreamPlayer` (or `AudioStreamPlayer2D`/`3D`), then drive it from code:

```gdscript
var shot: AudioStreamPlayer3D = $Gun/Shot   # stream = weapon.wavegraph

func fire(distance_to_listener: float) -> void:
	shot.set("parameters/distance", clampf(distance_to_listener / 60.0, 0.0, 1.0))
	shot.play()
```

The sounds in `sounds/` are synthesized by `tools/make_example_sounds.py` and are CC0. Replace them with your own recordings: select the Random Clip node and drop new files onto its clip set.
