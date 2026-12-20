# Laser

A blaster made only from synthesis nodes, driven by a **trigger input**.

- **Setup**: assign `laser.wavegraph` to an `AudioStreamPlayer` and call `play()` once (the Output's **Hold** keeps the voice open).
- **Fire**: `(player.stream as WaveGraph).fire("fire")` for each shot. Shots retrigger the envelopes, so rapid fire works on one voice.
- **Charge** (0–1, follows changes): raises the pitch and brightness of the sweep.

Graph: Graph Input `fire` → Envelope AD (pitch sweep) and ADSR (level) → Math → two Oscillators (saw, square) → Mix → Filter (cutoff follows the sweep) → Gain (ADSR) → Chorus → Delay → Output (Hold on).

Expected sound: a bright "pew" that falls about two octaves in a quarter second, with a faint echo at 140 ms.
