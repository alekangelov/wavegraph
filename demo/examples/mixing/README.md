# Mixing

Snapshots and a duck rule on top of Godot's buses (see [docs/mixing.md](../../../docs/mixing.md)).

- `music.wavegraph`: a music bed of three Loop Clips (the pad, bass and drums stems of the music example), category `music`. Plays on the **Music** bus.
- `dialogue.wavegraph`: RPG-style dialogue babble: eight voice blips (four recorded vowel sounds, random pitch ±1.5 semitones) 160 ms apart, category `dialogue`, priority 10, normalized to -20 LUFS. Plays on the **Dialogue** bus. The scene limits the category to one voice with `refuse_new`, so a line never talks over itself.
- `duck_music_under_dialogue.tres` (`WaveGraphDuckRule`): while any `dialogue` voice is above -45 dB the Music bus goes down 12 dB (60 ms attack, 250 ms hold, 700 ms release).
- `underwater.tres` (`WaveGraphMixSnapshot`): Music -6 dB, its low-pass switched on and swept to 500 Hz. Pushed at priority 0.
- `pause_menu.tres`: Music -14 dB and the Dialogue bus muted. Pushed at priority 10, so it wins over Underwater while both are in.
- `mix_settings.tres` (`WaveGraphMixSettings`): the categories (dialogue: one voice, `refuse_new`, HDR priority 2, plays on Dialogue; music plays on Music), the duck rule above, and a console loudness target (-24 LUFS ±2) for WaveGraph Studio's meter. The scene applies it with `mixer.apply_settings()`.

```gdscript
var mixer := WaveGraphMixer.get_singleton()
mixer.add_duck_rule(preload("res://examples/mixing/duck_music_under_dialogue.tres"))
mixer.push_snapshot(preload("res://examples/mixing/underwater.tres"), 400.0, 0)
mixer.pop_snapshot(preload("res://examples/mixing/underwater.tres"), 400.0)
```

The buses come from the demo's `default_bus_layout.tres` (Master, SFX with Weapons, Foley and Ambience under it, UI, Music with a low-pass, Dialogue, Reverb). WaveGraph Studio's Mixer edits all of these files.
Open `mixing.tscn`, press Speak, then toggle the snapshots. Headless check: `godot --headless --path demo res://examples/mixing/mixing.tscn -- --selftest` prints the bus levels.
