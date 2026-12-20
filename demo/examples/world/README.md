# World example

Sounds that know where they are (see [docs/world.md](../../../docs/world.md)):

- **Pass-by** (`world_passby.wavegraph`): a drone drives past at 25 m/s. The `passby_whoosh.wavegraph` sub-graph adds Doppler (pitch up on approach, down as it leaves), distance loudness and an air whoosh as it rushes by.
- **Occlusion and rooms** (`world_occlusion.wavegraph`): a machine hum in a hall behind a wall. Occlusion closes a low-pass (12 kHz to 600 Hz) and lowers the level; the Room output picks the reverb with a State Blend (0 outside: dry, 1: small room, 2: hall).
- **Impacts** (`impact.wavegraph`): crates with a `WaveGraphImpactEmitter`. The material picks a clip set, energy sets the loudness, gentle touches stay silent, and loud crashes get a caption.
- **Captions** (`caption_ui.gd`): subtitles with a direction arrow and on-screen markers.

## Try it

Run the demo and choose **World**, or open `examples/world/world.tscn` and press F6. Left/Right turn the listener, W removes the wall, Space drops a crate.

## Use it in your game

```gdscript
# A sound that follows the world: any AudioStreamPlayer3D with a WaveGraph
# that uses Spatial Info, plus one child node.
var emitter := WaveGraphEmitter3D.new()
$Machine/Hum.add_child(emitter)

# A room: an Area3D with a shape.
var hall := WaveGraphReverbZone3D.new()
hall.zone = 2

# A rigid body that sounds when it hits things: an AudioStreamPlayer3D with
# impact.wavegraph and a WaveGraphImpactEmitter, both children of the body.
```

The graphs are written by `demo/tools/make_world_examples.gd`. The impact clips reuse the demo's footstep and weapon sounds; replace them with your own per material.
