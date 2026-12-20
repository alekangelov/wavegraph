# Laser

A blaster made only from synthesis nodes, driven by a **trigger input**.

- **Setup**: assign `laser.wavegraph` to an `AudioStreamPlayer` and call `play()` once (the Output's **Hold** keeps the voice open).
- **Fire**: `(player.stream as WaveGraph).fire("fire")` for each shot. Shots retrigger the envelopes, so rapid fire works on one voice.
- **Charge** (0–1, follows changes): raises the pitch and brightness of the sweep.

Layers, all retriggered by each shot:

- **Core**: three detuned saws (±0.9%) and a sub-octave pulse whose pitch falls along an exponential sweep (about 2.9 kHz to 230 Hz; Charge scales it), through a resonant low-pass that closes with the sweep.
- **FM zap**: a sine carrier modulated at an inharmonic ratio (2.41), its index decaying in 70 ms.
- **Noise click**: a 14 ms burst of high-passed white noise for the attack.
- **Air**: band-passed pink noise that follows the sweep.
- **Sub thump**: a sine dropping 150 to 45 Hz.

Then soft drive, chorus, a ping-pong delay (235 ms), a reverb and a limiter.

Expected sound: a punchy, bright "pew" with a metallic edge that falls about three octaves, a thump underneath and an echo trailing off.
