# UI blip example

A button click made of three recorded layers that share one random pitch (±2 semitones each press):

- **Click**: one of five mechanical switch recordings (the transient).
- **Tone**: one of three soft tonal blips underneath (the "UI" colour).
- **Thock**: a low knock for weight.

A presence EQ, a tiny room and a limiter finish it. A **Cooldown** (80 ms, shared by every voice of the graph) blocks accidental double clicks. The "Double-click ×5" button fires five plays in the same frame; you hear one.

What you should hear: a tactile, slightly different click every press, and never a flam.

## Try it

Run the demo project and choose **UI blip** in the examples menu, or open `examples/ui/ui.tscn` and press F6. Open `ui.wavegraph` to see and edit the graph.

## Use it in your game

Assign `ui.wavegraph` to an `AudioStreamPlayer` (or `AudioStreamPlayer2D`/`3D`), then drive it from code:

```gdscript
@onready var blip: AudioStreamPlayer = $UI/Blip   # stream = ui.wavegraph

func _on_button_pressed() -> void:
	blip.play()
```

The clips in `sounds/` are CC0 recordings (Kenney and OpenGameArt; every file's source and processing is in [CREDITS.md](../../CREDITS.md)). Replace them with your own: select a Random Clip node and drop new files onto its clip set.
