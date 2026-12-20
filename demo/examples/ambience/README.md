# Ambience example

Two environments, each a bed plus randomized one-shots:

- **Forest:** a 24 s stereo park recording (birds, leaves, distant life) and a wind layer, plus two bird emitters that pick one of eight recorded calls every 2.3 s and 3.7 s (with a chance), each with random pitch, gain and pan, through a light reverb.
- **Cave:** a dungeon wind-and-water bed, plus two drip emitters (six recorded drops, random pitch down to -7 semitones, random gain and pan) through a large, dark reverb.

The beds are seamless loops (crossfaded at the seam), so they never run out. Changing **Place** while it plays crossfades between the environments over two seconds (equal power, so the level doesn't dip).

What you should hear: a lively, never-repeating forest that turns into a cold, echoing cave when you switch places.

## Try it

Run the demo project and choose **Ambience** in the examples menu, or open `examples/ambience/ambience.tscn` and press F6. Open `ambience.wavegraph` to see and edit the graph.

## Use it in your game

Assign `ambience.wavegraph` to an `AudioStreamPlayer` (or `AudioStreamPlayer2D`/`3D`), then drive it from code:

```gdscript
@onready var ambience: AudioStreamPlayer = $Ambience   # stream = ambience.wavegraph

func _ready() -> void:
	ambience.play()

func _on_area_entered_cave() -> void:
	ambience.set("parameters/place", 1)   # 0 = Forest, 1 = Cave
```

The clips in `sounds/` are CC0 recordings (Kenney and OpenGameArt; every file's source and processing is in [CREDITS.md](../../CREDITS.md)). Replace them with your own: select a Random Clip node and drop new files onto its clip set.
