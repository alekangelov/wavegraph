# Weapon example

A gunshot built like a game weapon: five layers of real recordings, each with its own random pick, pitch and gain, and exact timing (Trigger Delay):

- **Crack**: one of six close-mic'd shot transients (160 ms), re-pitched up to ±0.8 semitones.
- **Body**: one of six black-powder shots, the weight of the shot (±1 semitone).
- **Sub**: a low-frequency boom under it, pitched down 0-2 semitones.
- **Mechanism**: the action cycling 56 ms later (one of three metal clicks), only audible up close.
- **Tail**: the shot's echo off the surroundings, 40 ms in, 1.1 s long (unpitched so every shot's length is exact).

**Distance** (0 = close, 1 = far) is captured when each shot starts: far shots lose crack, body, sub and mechanism, keep more tail, and get duller (a low-pass from 18 kHz down to 2.2 kHz). A presence EQ, a gentle compressor and a limiter finish it.

What you should hear: a sharp, heavy shot with a mechanical click and a room tail up close; a distant, muffled report with a long echo far away. Rapid fire overlaps without cutting earlier shots short (Max Polyphony 8).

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

The clips in `sounds/` are CC0 recordings (Kenney and OpenGameArt; every file's source and processing is in [CREDITS.md](../../CREDITS.md)). Replace them with your own: select a Random Clip node and drop new files onto its clip set.
