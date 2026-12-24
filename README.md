# WaveGraph for Godot

The open-source Godot bridge for **WaveGraph**, node-graph game audio.

- **This repo (Apache-2.0):** the Godot addon. It plays WaveGraph sounds and music in your game, provides the emitters, and connects your project to **WaveGraph Studio** for authoring, live editing and profiling.
- **Free, closed source:** the WaveGraph runtime (the engine and nodes), WaveGraph Studio, and Studio's MCP server for controlling Studio from Claude. The addon talks to the runtime through its public C API (`include/wavegraph/wg.h`).

## What is open and what is closed

| Part | Where | License |
| --- | --- | --- |
| Godot bridge (GDExtension glue: `WaveGraph`, `WaveGraphPlayback`, `WaveGraphMusic`, `WaveGraphReference`, `WaveGraphMixer` and its resources, `WaveGraphServer`, `WaveGraphStates`, `WaveGraphSpatial`, `WaveGraphSurround`, `WaveGraphBinaural`, `WaveGraphAmbisonic`, `WaveGraphObjectOutput`, `WaveGraphDialogue`, `WaveGraphMidi`, `WaveGraphLipSync`, `WaveGraphCaptions`, the `.wavegraph` / `.wavemusic` loaders and savers, the Live Link endpoint for Studio) | `src/` | Apache-2.0 |
| Addon scripts (emitters, impact emitter, reverb zones, rooms, portals, the acoustics scheduler, haptics, editor plugin) | `demo/addons/wavegraph/` | Apache-2.0 |
| Public headers: the runtime's C API and the node-pack SDK | `include/wavegraph/wg.h`, `include/wavegraph/wavegraph_sdk.h` | Apache-2.0 |
| Tests and the demo project | `demo/`, `tools/` | Apache-2.0 |
| WaveGraph runtime (graph engine, nodes, compiler, mixing, music, loudness) | `wavegraph_runtime.dll` / `libwavegraph_runtime.so` / `.dylib`, shipped as a binary | closed, free |
| WaveGraph Studio and its MCP server | separate download | closed, free |

The bridge contains no engine code. Every sound, graph edit, compile and mix goes through the runtime's C API.

## Using the addon

Copy `addons/wavegraph/` from a release (bridge and runtime binaries side by side in `bin/`) into your project and enable the plugin.

- Assign a `.wavegraph` file to any `AudioStreamPlayer` (2D/3D too). Graph inputs appear as `parameters/<name>`; fire triggers with `get_stream_playback().fire("name")` or graph-wide with `WaveGraph.fire("name")`.
- `.wavemusic` files are `WaveGraphMusic` streams: `set_state()`, `play_stinger()`, `set_tempo(bpm, ramp_seconds)` (gameplay moves the music clock; `set_tempo_mode("clock" | "resample")` says whether clips keep their speed and pitch or follow it), and the `beat`, `bar`, `marker`, `state_changed` signals.
- `WaveGraphMixer` (singleton) runs snapshots, duck rules, voice categories and HDR on Godot's buses.
- **Sound banks** (`.wgbank`, built with WaveGraph's bank builder for one platform; plays at any mix rate, and costs least at the one it was built for): `WaveGraph.load_bank(path)` returns `{ "res://name.wavegraph": WaveGraph }`, streams you assign to players like any graph (inputs, triggers, mixing); they have no document, so they can't be edited or live-patched. Clips can be held decoded, compressed (PCM16, ADPCM, Vorbis, Opus; decoded per voice) or streamed from the bank file. Banks are read through Godot's file access, so they work inside the exported `.pck` (export `*.wgbank` as non-resource files) or anywhere on disk. DLC: a patch bank (built with `--requires base`) loads only after its base, overrides the base's graphs and clips by name; `WaveGraph.find_bank_graph(name)` resolves a graph across the loaded banks (a patch over its base), `get_loaded_banks()` lists them, `get_bank_info(path)` reads a bank's name, version, requirements and hashes, and `load_bank_manifest(path)` loads a `wgtool bank manifest` in its load order, checking each file's hashes. `WaveGraph.get_memory_stats()` reports bytes and budgets per category (decoded, compressed, stream heads, stream buffers, readers, banks) and stream counters (starvations, refusals); `set_memory_budget()` and `set_load_policy()` set budgets and how clips without their own setting are held.
- **Sounds on game objects** (`WaveGraphServer`): play graphs on any `Node3D` or `Node2D` without an `AudioStreamPlayer` per sound. See below.
- Author in **WaveGraph Studio**: double-click a `.wavegraph` or `.wavemusic` file, use the inspector's **Open in WaveGraph Studio** button, or **Project > Tools > Open in WaveGraph Studio**. Set Studio's location in **Editor Settings > WaveGraph > Studio > Path** (or the `WAVEGRAPH_STUDIO` environment variable) if it isn't in the default install folder. The inspector shows a read-only summary of a graph (inputs, diagnostics).
- **Lip sync**: a clip's `<clip file>.wgvisemes` sidecar (made by WaveGraph Studio or `wgtool lipsync`) loads with the clip. While a voice plays it, `get_stream_playback().get_visemes()` returns the mouth for what is heard now (`viseme`, 15 `weights`, `jaw_open`, `clip_time`); `get_viseme_weights(1)` gives ARKit blendshape weights and `get_viseme_weights(2)` the five 2D shapes (rest, A, E, O, M). The `WaveGraphLipSync` node drives a `MeshInstance3D` (ARKit or `viseme_<name>` blendshapes), a `Sprite2D` (5 mouth frames) or an `AnimatedSprite2D` (animations named rest, A, E, O, M) from a player and emits `visemes_changed`. A stale sidecar (the clip changed after it was made) is reported and never used. Exported games: add `*.wgvisemes` to the export preset's non-resource filter. Demos: `demo/lipsync/lipsync_2d.tscn` and `lipsync_3d.tscn`.

If the runtime library is missing, or its API version doesn't match the bridge, the addon registers nothing and prints why.

Godot 4.8 and older: the first headless `--import` (or `--export-*`) of a project that has no `.godot` folder yet can crash as it exits, after the import finished. It's an editor bug that any newly found GDExtension can trigger (a documentation-generation call queued by loading the extension runs after the editor freed its docs), fixed upstream by godotengine/godot@d245eabd1c. Run the import a second time; from then on the extension loads at startup and the session exits cleanly.

In exported games the source `.wav` / `.ogg` files aren't on disk; the bridge decodes clips through Godot's own imported `AudioStream`s and hands the runtime PCM (`wg_host.load_clip`), so every format Godot imports works.

### Sounds on game objects

```gdscript
var h := WaveGraphServer.post(preload("res://sfx/engine.wavegraph"), $Truck, {"rpm": 900.0})
WaveGraphServer.set_parameter($Truck, "load", 0.4)   # every sound on the truck, and the ones posted later
WaveGraphServer.set_parameter(h, "rpm", 2400.0)      # this sound only
WaveGraphServer.fire(h, "gear")                      # a trigger (a node reaches all its sounds)
WaveGraphServer.stop(h, 0.3)                         # fade out over 0.3 s
WaveGraphServer.stop_all($Truck)
WaveGraphServer.post("res://sfx/horn.wavegraph", $Truck)   # a path works too
```

`post(graph_or_path, node, params := {}, bus := "")` returns a handle (0 when the graph's voice category refused the sound). The node is the sound's game object: a `Node3D`, a `Node2D`, or `null` for a sound with no position. One `AudioStreamPlayer` per bus plays every posted sound: the runtime mixes all voices of a bus into it (`wg_voice_mixer_*`), so a thousand emitters cost one player, not a thousand.

- **Positions** are read once per frame, in one batch: for each object the server reads its global position, works out its velocity, and hands every voice's emitter to the runtime, which sets the graph's world inputs (`_wg_distance`, `_wg_azimuth`, `_wg_elevation`, `_wg_approach`, plus `_wg_occlusion` and `_wg_room` set with `set_parameter(node, "_wg_occlusion", v)`), the distance attenuation and the stereo pan. 3D objects measure against the current `AudioListener3D` (else the camera), 2D objects against the `AudioListener2D` (else the `Camera2D`, else the screen centre); `set_listener(node)` overrides both.
- **Attenuation** defaults to `AudioStreamPlayer3D`'s (inverse distance, unit size 10, max +3 dB) for 3D and `AudioStreamPlayer2D`'s (linear over 2000 px) for 2D. `configure(node, {"attenuation": "inverse" | "inverse_square" | "logarithmic" | "linear" | "none", "unit_size", "max_distance", "exponent", "max_db", "panning", "volume_db"})` changes one object; `set_defaults(for_2d, {...})` all new ones.
- **Voices** go through the voice registry like players' voices: the graph's category limits and stealing (farthest uses the server's distances), virtual voices (audibility = volume × attenuation), HDR.
- **Threads:** `set_voice_threads(n)` (or the project setting `wavegraph/mixing/voice_threads`) renders each bus's voices on `n` threads (default 1; 0 = one per core but one, at most 8). The output is bit-identical to one thread: voices render into their own buffers and are added in a fixed order, and the voices of a graph that uses its shared random state (Random Clip, Random, Chance, Cooldown, Clip Sequence, Noise, LFO, Step Sequencer, Impact, pack nodes) render in order on one thread. Details: the runtime's `docs/runtime.md` "CPU and threads".
- **Buses:** `bus` names one; otherwise the bus the project's mix settings give the graph's category, else `set_default_bus()` (Master).
- **Cleanup:** when an object leaves the tree, its sounds fade out over 30 ms and its parameters go. A sound that ends by itself emits `WaveGraphServer.get_singleton().finished(handle)`.
- **Inspection:** `is_playing(h)`, `get_handles(node)`, `get_node(h)`, `get_parameter(h | node, name)`, `get_gains(h)`, `get_emitters()`, `get_stats()` (voices, objects, main-thread update µs, mix µs per callback, `voice_threads`, `parallel_calls`). Studio's profiler shows the object each voice played on, and its MCP tool `live_emitters` lists them from a linked game.
- **Tests and tools:** `set_output_enabled(false)` drops the bus players so `mix(frames, bus)` can render offline; `set_auto_update(false)` plus `update(delta)` drives frames by hand.

Cost at 1,000 moving 3D emitters (`demo/tests/step47_server.gd -- --only=bench`, prints `STEP47 BENCH` lines; 44.1 kHz, 512-frame callbacks, Ryzen 7 5800X): the main-thread update takes 0.3-0.6 ms per frame (under a microsecond per emitter). The audio thread is the graphs themselves: 7-8 ms per 11.6 ms callback with all 1,000 audible (a tone, a distance curve and a filter each), 4 ms when a 50 m max distance leaves three quarters of them virtual, 2.5-3 ms for 1,000 footstep graphs stepping about once a second.

### Global states and parameters

```gdscript
WaveGraph.set_state("combat", "on")              # every graph and music hears it
WaveGraph.set_global_parameter("intensity", 0.8)
WaveGraphStates.state_changed.connect(func(group, state, previous): print(group, " -> ", state))
```

The `WaveGraphStates` singleton is the project-wide store: state groups (switches such as a footstep `surface`) and global game parameters. Graphs read them through Global State and Global Parameter nodes, and a `.wavemusic` can follow a group. Definitions (states, defaults, per-group transitions with a fade or a beat/bar sync, parameter ranges and smoothing) load from the project setting `wavegraph/states/definitions` (`res://wavegraph_states.json` by default). Each change lands on a voice's next mix, sample-exact; `get_state`, `get_global_parameter`, `get_snapshot`, `reset` and the `global_parameter_changed` signal cover the rest. Studio auditions states and pushes them to a running game over Live Link. Test: `demo/tests/step48_states.gd`.

### Rooms, portals, occlusion and reflections

`WaveGraphRoom` (a box-shaped zone with surface materials), `WaveGraphPortal` (a doorway, window or hatch between rooms; `open` 0-1 from a door's script) and `WaveGraphEmitter3D` work together: a sound in another room reaches the listener through the portals (the path, diffraction round the opening's edges, the extra distance), walls and closed portals occlude it, objects in the same room obstruct the direct path, and a room with reflections on adds first-order early reflections per surface material. Rays come from one per-physics-frame budget (`WaveGraphAcoustics`, loudest sounds first, values smoothed). Graphs use the Propagation and Early Reflections nodes; `WaveGraphSpatial` exposes the solver (`solve_propagation`, `image_source`, layouts, `pan_gains`, `downmix`) to game code. Studio's Rooms view shows the paths live from a connected game. Demo: `demo/examples/world/rooms_portals.tscn`; test: `demo/tests/step44_spatial.gd`.

### Surround output

`WaveGraphSurround` (an `AudioStream`) plays a graph in Godot's speaker mode (5.1, 7.1) as a bed or panned to an azimuth/elevation; put an `AudioEffectWaveGraphSurround` on the player's bus to write the extra channel pairs. In stereo it plays the downmix.

### Objects, binaural and ambisonics

- `WaveGraphBinaural` (an `AudioStream`): a graph rendered through HRTFs at an azimuth, elevation and distance, for headphones on every platform.
- `WaveGraphAmbisonic` (an `AudioStream`): an AmbiX recording (first to third order) turned with the listener and decoded to binaural or stereo.
- `WaveGraphObjectOutput` (a node, opt-in): plays graphs as audio objects that follow their nodes through the platform's object renderer (Windows spatial audio), with an object budget that folds overflow into a bed; a null device renders the same without hardware and can write an ADM BWF file. Test: `demo/tests/step46_objects.gd`.

### Dialogue and languages

`WaveGraphDialogue` loads the project's line table (`.wgdialogue`, made in WaveGraph Studio). `WaveGraph.post_dialogue("guard_042", $Guard)` plays a line by id in the current language (`set_language("de")`, with a fallback chain) from per-language banks or the table's files, a placeholder while a take is missing; `play_conversation` runs a sequence of lines. Signals: `line_started`, `subtitle(text, duration)` at each cue, `line_finished`. Test: `demo/tests/step50_dialogue.gd`.

### MIDI and haptics

- `WaveGraphMidi` reads Standard MIDI Files. `WaveGraphMusic.play_midi(midi, instrument_graph, options)` plays a MIDI track locked to the music's beats (`stop_midi(track)`); `WaveGraph.render_midi()` renders one offline.
- Live MIDI: `WaveGraph.midi_event(status, data1, data2)`, `midi_note_on(note, velocity, channel)`, `midi_note_off(note, channel)` reach every graph's MIDI Note and MIDI CC nodes.
- Graphs send audio to Output Port nodes; `WaveGraph.get_haptics("haptics")` returns that port's strong/weak/frequency analysis and the `WaveGraphHaptics` node turns it into `Input.start_joy_vibration` each frame.
- Test: `demo/tests/step53_midi_haptics.gd`.

### Accessibility: mono fold, balance and hearing profiles

- `WaveGraphMixer.set_accessibility_profile("dialogue_clarity", 500.0)` fades in a built-in hearing profile: `mild_hf_loss`, `moderate_hf_loss`, `low_frequency_loss`, `tinnitus`, `dialogue_clarity`, `night_mode` (`get_accessibility_profiles()` lists them with their parameters). `accessibility_amount` (0-1) scales it.
- `accessibility_mono = true` folds the mix to mono with a level-preserving law (`accessibility_mono_law_db`: -3 by default, or -6), so a player with one ear or one speaker hears everything; `accessibility_balance` (-1..1) moves it to one side for single-sided hearing loss.
- Profiles are snapshots too: `push_snapshot(mixer.get_accessibility_snapshot("night_mode"), 400.0)`, or any `WaveGraphMixSnapshot` with `accessibility_profile` set, blends by weight and priority; the player's own profile sits on top.
- The DSP (EQ, compression, limiter, fold, balance) is the runtime's `wg_accessibility` stage in an `AudioEffectWaveGraphAccessibility` the mixer puts last on `accessibility_bus` (Master) the first time accessibility does anything; dialogue-up / others-down goes through the voice categories (`set_accessibility_dialogue_categories`). `get_accessibility_meter()` reads L/R correlation, the fold's level change (what cancels in mono) and gain reduction. `WaveGraphMixSettings` stores the startup profile and listener settings (`accessibility_*`).
- Test: `demo/tests/step58_accessibility.gd`.

### Variants and node presets

- A variant is a `.wavegraph` whose `"extends"` names a parent graph and that stores only overrides: node settings and clip sets by node id, input defaults, removed nodes and wires, plus the nodes it adds. It loads, plays and edits like any graph. Edits made with the normal calls become overrides, and edits to the parent reach the variant. `make_variant_text()` starts one from a saved graph. `is_variant()`, `get_parent_path()`, `get_inheritance()`, `get_flattened_text()`, `get_node_origin(id)`, `is_overridden(id, key)`, `revert_override(id, key)` and `revert_input_override(input, key)` inspect and revert it. Cycles, a missing parent and overrides whose parent node is gone show in `get_diagnostics()`.
- Node presets: `WaveGraph.get_factory_presets(type)` returns the presets that ship for the effect nodes and the physical models. `WaveGraph.list_presets(type, dir)` adds the project's `res://wavegraph_presets/<type>/*.wgpreset` files. Use `apply_preset(id, preset)`, `preset_diff(id, preset)`, `make_preset(id, name)` and `save_preset(id, name, dir)` on a node.
- Test: `demo/tests/step54_reuse.gd`.

### Samples outside the project

WaveGraph Studio's Samples panel lets graphs, music and dialogue tables name a clip by its absolute path while you work (a sample library on another drive), so trying sounds never fills the project.

- In the editor and in the game, a clip that isn't an imported resource but exists as a file plays anyway: the bridge decodes WAV, Ogg Vorbis and MP3 with Godot's runtime loaders. FLAC has no runtime decoder; import it (it reports how).
- Exporting packs them: `addons/wavegraph/editor/export_plugin.gd` rewrites every absolute clip path in the exported copy of each `.wavegraph`, `.wavemusic` and `.wgdialogue` to `res://wavegraph_samples/<id>/<file>` and packs the file (and its `.wgvisemes` lip-sync sidecar) there. The project's files don't change. Missing files and FLAC are reported as export warnings.
- Absolute clip paths aren't reported as resource dependencies.
- To keep them in the project for good (imported like any audio), use Studio's Build > Collect Samples into Project.
- Tests: `demo/tests/step62_external_samples.gd`; the whole export, with the outside folder moved away before the exported game runs: `bash tools/export_external_samples_check.sh /path/to/godot` (needs the export templates).

### Captures: record a session, replay it bit for bit

In a debug game (run from the editor or a debug export; release exports never record):

```gdscript
WaveGraph.live_record_start(16384)             # ERR_UNAVAILABLE in release builds
# ... play ...
var capture := WaveGraph.live_record_stop()    # a Dictionary: save it with JSON.stringify(capture, "\t", true, true)
var r := WaveGraph.render_capture(capture)     # {ok, samples: PackedVector2Array, frames, rate, hash, voices, events, applied, warnings}
```

A capture holds every graph play, `parameters/<name>` write and `fire()`, every sound posted with `WaveGraphServer` (its parameters and attenuation settings), stops, object and listener movement (when they moved), `set_state` / `set_global_parameter` changes, and music plays, state changes, stingers and layer parameters, each on its output frame; plus the states in force when recording started and the text of every graph and music involved. Recording runs on the main thread, never in the audio callback.

`render_capture(capture, options)` replays it offline: events land on their exact frame, voices get fixed seeds in start order and render in 512-frame callbacks, so the same capture gives the same samples and `hash` every time (a one-graph capture renders exactly what `render_voice()` renders). Options: `tail` (seconds after the last event, default 2), `rate`, `max_frames`, `graphs` (`{path: .wavegraph text}`: the same gameplay through an edited graph), `from_files` (load the project's current files instead of the captured documents), `only` (some graphs' voices). The global states are put back afterwards. Emitters get the voice mixer's attenuation, pan and `_wg_*` inputs; the replay is the WaveGraph part of the mix, before Godot's buses. WaveGraph Studio records over Live Link, replays captures A/B against your edits, and `wgtool replay` checks a pinned hash in scripts. Test: `demo/tests/step49_capture.gd`.

### Flag the moment something sounds wrong

In a debug game WaveGraph Studio can link to, press **F8** when something sounds wrong. The game keeps a rolling record of the last seconds, and sends Studio the sounds that were audible (inputs, random seed, picked clip, object, position, loudness) and a capture of the last 10 seconds. Studio lists the moment and opens any of its sounds with the values it had.

- Godot's editor stops the game it runs on F8, so a game started from the editor uses **F9** instead. The console prints the key at startup.
- Project Settings > `wavegraph/live_link/flag_key` is the key (`F8`, `Ctrl+F6`, `P`; empty: none). `wavegraph/live_link/flag_moments` turns the record off.
- `WaveGraph.flag_moment("the engine is too loud")` flags from code (a debug menu, a gamepad button) and returns the flag's number, or 0 when the record is off.
- Without Studio connected, the newest 8 flags wait in the game until it connects.
- Release exports have none of this: Live Link never listens there.
- To link Studio on another machine, turn on `wavegraph/live_link/lan` (off by default) and type the pairing code the game prints. `WaveGraph.get_live_link_pairing_code()` reads it; `WaveGraph.set_live_link_pairing_code("...")` before `WaveGraph.live_link_listen(port, true)`, or the environment variable `WAVEGRAPH_LIVE_CODE`, sets your own. Test: `demo/tests/step64_live_pairing.gd`.
- The record is a fixed ring (16384 changes, 60 seconds) filled by the calls that already feed captures, on the threads that run game code. The audio thread never touches it. When a game writes more than fits, the replay starts later and Studio says which sounds can't be exact.
- `render_capture(flag["recording"])` replays the window. It starts early enough to get sounds that were already playing right; `lead_in` is where the 10 seconds begin.
- Test: `demo/tests/step63_flag_moment.gd`.

## Building the bridge

You need the runtime SDK: `include/wavegraph/wg.h` (in this repo) and the runtime binary for your platform. The bridge never links the runtime; it loads `wavegraph_runtime` from the folder it was loaded from (exported games: next to the executable; the `.gdextension` lists it as a dependency so exports copy it).

```bash
# godot-cpp: a checkout at ./godot-cpp, or GODOT_CPP=<path>
pip install scons
scons platform=windows target=template_debug          # -> demo/addons/wavegraph/bin/
scons platform=linux target=template_release
# then put the runtime next to it:
cp <runtime>/wavegraph_runtime.dll demo/addons/wavegraph/bin/   # .so / .dylib elsewhere
```

Options: `GODOT_CPP=<path>`, `WG_SDK=<folder holding wavegraph/wg.h>` (default `include/`), `audit=yes` (counts allocations in the bridge's audio callbacks too; pair it with a runtime built with `-DWG_AUDIT=ON`), `testpack=yes` (also builds the test node pack the tests use).

### Other platforms

- **Static runtime** (`runtime=static runtime_dir=<folder>`): links a static runtime library (`wavegraph_runtime.lib` / `libwavegraph_runtime.a`) into the bridge instead of loading it at run time. Web and iOS always build this way; Android, Linux, macOS and Windows can. Nothing ships next to such a bridge. On Windows the static runtime must use the static C runtime, like godot-cpp.
- **Android** (`platform=android arch=arm64|x86_64`): the runtime for each ABI goes to `demo/addons/wavegraph/bin/android/<abi>/libwavegraph_runtime.so`; the `.gdextension` lists it so the export packs it into the APK.
- **Web** (`platform=web threads=no`, or `threads=yes`): a side module with the runtime linked in. Export with the extension-enabled (dlink) templates, Extensions Support on, and **Audio → General → Default Playback Type.web** set to **Stream**. A runtime built without threads has no streaming thread; the bridge then reads streamed clips once per frame on the main thread (`wg_stream_pump`).
- `obj_dir=<folder>` keeps object files of one configuration apart from another's.
- `tools/package_addon.sh <runtime-dir>` zips the addon with every bridge built and the runtime each dynamically linked one needs.

## The C API in one page

`include/wavegraph/wg.h` is plain C: opaque handles, fixed-width integers, UTF-8 text, no C++ or exceptions across it. `WG_API_VERSION` must match `wg_api_version()`; structs passed in carry `struct_size`.

- **Runtime:** `wg_runtime_create(host, mix_rate)` with a `wg_host` of callbacks (log, clip loading, sub-graph loading and saving, change notifications, node packs, captions).
- **Graphs:** `wg_graph_create`, `wg_graph_load_text`, `wg_graph_to_text`, `wg_graph_compile`, `wg_graph_diagnostics` (JSON), `wg_graph_render` (offline, seeded), `wg_graph_fire`, `wg_graph_set_inspect` (wire activity, node costs: opt-in), and `wg_graph_call(graph, method, args, result)` for the document and inspection surface (`add_node`, `connect_pins`, `get_inputs`, `get_wire_activity`, ...).
- **Voices:** `wg_voice_create/start/stop/destroy`, `wg_voice_mix` (audio thread: no allocation, locks, logging or IO), inputs by index (`wg_voice_find_input`, `wg_voice_set_input`, `wg_voice_fire`), mixing (`audibility`, `listener_distance`, virtual, refused).
- **Voice mixers:** `wg_voice_mixer_create`, `wg_voice_mixer_add` (sets a voice's spatial inputs and gains, starts it through admission and takes it over), `wg_voice_mixer_update` (one batch per frame: a `wg_listener` and a `wg_emitter` per voice; the runtime computes distance, direction, approach speed, attenuation and pan), `wg_voice_mixer_stop` (fade), `wg_voice_mixer_collect` (finished voices), `wg_voice_mixer_mix` (audio thread: every voice summed into one stereo buffer), `wg_voice_trace_id` (which traced voice is which).
- **Music:** `wg_music_*` (document and runtime state through `wg_music_call`), `wg_music_voice_*`, `wg_music_render`; beat and marker events come from `poll`.
- **Mixing:** voice registry calls through `wg_runtime_call` (`mix_set_category`, `mix_stats`, ...), `wg_duck_update`, `wg_hdr_update`, `wg_mix_blend_bus_level`.
- **Captions, audit:** `wg_caption_pop`, `wg_mix_stats_get`, `wg_audit_*`.
- **Banks, streaming, memory:** `wg_bank_load`, `wg_bank_graph` (a `wg_graph` that plays the bank's program), `wg_memory_stats_get`, `wg_memory_set_budget`, `wg_stream_configure`; a host calls `wg_stream_shutdown()` before the library goes away (the bridge does at extension shutdown). A runtime without threads (`wg_runtime_threads()` is 0) needs `wg_stream_pump()` once per frame on the main thread; `wg_platform_string()` names the build.
- **Node packs:** a GDExtension pack registers a `WaveGraphPack...` singleton whose `get_wavegraph_pack()` returns the address of its `WGPack` (`include/wavegraph/wavegraph_sdk.h`); the bridge hands every such pack to the runtime (`wg_host.list_packs`). `examples/sample_pack/` (Apache-2.0) is a complete pack in plain C without godot-cpp: one CMake-built library per platform that is both the GDExtension and the pack WaveGraph Studio and `wgtool` load through its `wavegraph_pack.json` manifest; `demo/tests/step55_sample_pack` checks it renders the same bits in Godot as in Studio.

### Typed JSON

`wg_*_call` arguments are a JSON array and results a JSON value, typed so Godot values cross unchanged: integers are numbers without a fraction or exponent, floats always have one, and other types are single-key objects: `{"$f":"nan"}`, `{"$v2":[x,y]}`, `{"$d":[k1,v1,...]}` (a dictionary with non-string keys), `{"$pi32":[...]}`, `{"$pi64":[...]}`, `{"$pf32":[...]}`, `{"$pf64":[...]}`, `{"$ps":[...]}`, `{"$pv2":[x0,y0,...]}`, `{"$pb":[...]}`.

## Tests

```bash
scons platform=windows target=template_debug testpack=yes
bash tools/run_tests.sh /path/to/godot          # every test at 44.1 and 48 kHz
bash tools/run_tests.sh /path/to/godot step28_music
bash tools/export_external_samples_check.sh /path/to/godot   # a real export (needs export templates)
```

`fresh_import` (part of a full run, or by name) imports a fresh copy of the addon into an empty project twice: the first session loads the bridge mid-scan, the second at startup. Both must print no errors and the second must exit cleanly (so must the first on Godot newer than 4.8, see the known exit crash above).

The suite runs headless through the bridge and the runtime and ends with `ALL TESTS PASSED`. With a runtime built with `-DWG_AUDIT=ON` and the bridge built with `audit=yes`, the stress, world, music and mixing tests also prove zero allocations in the audio callback (bridge glue included). `step25_node_pack` checks node packs; it also covers WaveGraph Pro when `demo/addons/wavegraph_pro` is installed.

## License

Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE). "WaveGraph" is a trademark; the license grants no rights to it (Apache-2.0, section 6).
