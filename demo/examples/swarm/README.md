# Swarm example

Hundreds of buzzing orbs, each with its own sound, without an `AudioStreamPlayer` per sound. Every orb posts `bee.wavegraph` on itself with `WaveGraphServer.post(graph, orb)`; the server reads every orb's position once per frame and the runtime mixes all voices into one player on the bus.

- **bee.wavegraph**: a saw oscillator whose frequency is the `pitch` parameter, Doppler from Spatial Info's approach speed, and a low-pass that closes with distance (6 kHz up close, 600 Hz at 40 m). Distance loudness and stereo pan come from the server (inverse distance, like `AudioStreamPlayer3D`).
- **Per-object parameters**: each orb gets its own pitch with `WaveGraphServer.set_parameter(orb, "pitch", hz)`, which reaches every sound on the orb, including ones posted later.
- **Cleanup**: removing an orb from the tree stops its sound.

## Try it

Run the demo and choose **Swarm**, or open `examples/swarm/swarm.tscn` and press F6. Up/Down add or remove 100 orbs, P picks new pitches, S stops every sound with a fade, Left/Right turn the listener. The label shows the server's cost: main-thread update per frame and audio mix per callback.

## Use it in your game

```gdscript
var h := WaveGraphServer.post(preload("res://sfx/bee.wavegraph"), self)
WaveGraphServer.set_parameter(self, "pitch", 180.0)
# ...
WaveGraphServer.stop(h, 0.5)
```
