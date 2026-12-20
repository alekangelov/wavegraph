# WaveGraph examples

| Example | Shows |
|---|---|
| [Footsteps](../footsteps_demo.tscn) | Surface chosen when a step starts; speed changes loudness live; weighted, non-repeating clip picks; overlapping voices. |
| [Weapon](weapon/README.md) | Layers with sample-exact timing (Trigger Delay); one random pitch shared by two layers; distance shaping crack, tail and tone. |
| [Engine](engine/README.md) | Continuous loops (Loop Clip) following RPM in pitch and mix, without retriggering or clicks. |
| [Ambience](ambience/README.md) | Endless loops; State Blend crossfading between two environments; a reverb on one branch. |
| [UI blip](ui/README.md) | Bounded pitch variation; a graph-wide Cooldown that swallows double clicks. |
| [Laser](laser/README.md) | Synthesis only (Oscillator, Envelope, ADSR, Filter, Chorus); one held voice fired from game code with a trigger input. |
| [Mixing](mixing/README.md) | Mix snapshots by priority (Underwater, Pause menu), a duck rule (dialogue ducks music), a voice category limit and loudness normalization. |
| [World](world/README.md) | Spatial Info from an emitter: Doppler pass-by, occlusion and reverb zones, rigid-body impacts, captions with direction. |
| [Music](music/README.md) | Interactive music (WaveGraphMusic): states with a random no-repeat playlist, a bar-synced transition through a bridge, a marker-synced return, stingers on the beat and bar, an intensity layer. |

Each example has a `.wavegraph`, a runnable scene and its sounds. The demo project's main scene (`examples/menu.tscn`) lists them all.
