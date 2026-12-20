# Interactive music

`music.wavemusic` is a small adaptive score at 120 BPM, 4/4 (stems synthesized by `tools/make_music_sounds.py`, file written by `demo/tools/build_music_example.gd`).

- **States**: `explore` plays `explore_a` and `explore_b` in random order, never the same one twice in a row; `combat` loops `combat`; `silence` has no playlist, so the music fades out.
- **Transitions**: explore → combat waits for the next bar and plays the one-bar `fill` bridge first; combat → explore waits for the `half` marker (the start of bar 2) and fades the combat stems over 250 ms; anything → silence fades over 2 s from the next beat; silence → anything starts at once with a 500 ms fade-in.
- **Intensity layer** (`parameters/intensity`, 0–1, smoothed over 400 ms): brings in the explore drums between 0.2 and 0.6, and raises the combat lead from a quarter to full.
- **Stingers**: `hit` on the next beat, `victory` on the next bar.

```gdscript
$Music.stream = preload("res://examples/music/music.wavemusic")
$Music.play()
var music: WaveGraphMusic = $Music.stream
music.set_state("combat")             # lands on the next bar line
music.play_stinger("hit")             # lands on the next beat
$Music.set("parameters/intensity", 0.8)
music.beat.connect(func(bar, beat): print(bar, ".", beat))
```

Run `godot --path demo res://examples/music/music.tscn -- --selftest` to check it headless.
