# Ambience example

Two environment loops that never run out (their seams are crossfaded):

- **Forest:** wind and occasional birds.
- **Cave:** a low drone with drips, through a reverb.

Changing **Place** while it plays crossfades between them over two seconds (equal power, so the level doesn't dip).

What you should hear: a continuous bed that changes character smoothly when you switch places.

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

The sounds in `sounds/` are synthesized by `tools/make_example_sounds.py` and are CC0. Replace them with your own recordings: select the Random Clip node and drop new files onto its clip set.
