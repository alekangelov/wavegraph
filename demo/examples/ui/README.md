# UI blip example

A short interface blip:

- Pitch varies within ±2 semitones each time, so repeated clicks don't sound mechanical.
- A **Cooldown** (80 ms, shared by every voice of the graph) blocks accidental double clicks. The "Double-click ×5" button fires five plays in the same frame; you hear one.

What you should hear: a crisp blip that's slightly different every press, and never a flam.

## Try it

Run the demo project and choose **UI blip** in the examples menu, or open `examples/ui/ui.tscn` and press F6. Open `ui.wavegraph` to see and edit the graph.

## Use it in your game

Assign `ui.wavegraph` to an `AudioStreamPlayer` (or `AudioStreamPlayer2D`/`3D`), then drive it from code:

```gdscript
@onready var blip: AudioStreamPlayer = $UI/Blip   # stream = ui.wavegraph

func _on_button_pressed() -> void:
	blip.play()
```

The sounds in `sounds/` are synthesized by `tools/make_example_sounds.py` and are CC0. Replace them with your own recordings: select the Random Clip node and drop new files onto its clip set.
