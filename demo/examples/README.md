# WaveGraph examples

| Example | Shows |
|---|---|
| [Footsteps](../footsteps_demo.tscn) | Recorded steps in layers (main step, heel weight, grit, clothing) with 6-8 variations per surface, no repeats, random pitch and gain; the surface is chosen when a step starts; speed changes loudness and brightness live; overlapping voices. |
| [Weapon](weapon/README.md) | Five recorded layers (crack, body, sub, mechanism, tail) with sample-exact timing (Trigger Delay) and per-layer random pick, pitch and gain; distance reshapes the mix and tone. |
| [Engine](engine/README.md) | Recorded engine loops (Loop Clip) crossfaded and pitched by RPM, a firing-rate synth layer, load driving filter and distortion; no retriggering or clicks. |
| [Ambience](ambience/README.md) | Stereo recorded beds plus randomized one-shots (birds, drips) with random pitch, gain and pan; State Blend crossfading two environments; reverbs. |
| [UI blip](ui/README.md) | Three recorded layers sharing one bounded random pitch; a graph-wide Cooldown that swallows double clicks. |
| [Laser](laser/README.md) | Rich synthesis only: detuned saws, FM, noise transient, pitch and filter sweeps, sub thump, drive, chorus, delay and reverb; one held voice fired from game code with a trigger input. |
| [Mixing](mixing/README.md) | Mix snapshots by priority (Underwater, Pause menu), a duck rule (dialogue ducks music), a voice category limit and loudness normalization. |
| [World](world/README.md) | Spatial Info from an emitter: Doppler pass-by, occlusion and reverb zones, rigid-body impacts, captions with direction. |
| [Music](music/README.md) | Interactive music (WaveGraphMusic): states with a random no-repeat playlist, a bar-synced transition through a bridge, a marker-synced return, stingers on the beat and bar, an intensity layer. |
| [Swarm](swarm/README.md) | Sounds posted on game objects with `WaveGraphServer`: hundreds of moving orbs, one player, per-object parameters, cleanup when an object leaves the tree. |

Each example has a `.wavegraph`, a runnable scene and its sounds (CC0 recordings, see [CREDITS.md](../CREDITS.md)). The demo project's main scene (`examples/menu.tscn`) lists them all.
