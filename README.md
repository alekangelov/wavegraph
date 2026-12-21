# WaveGraph for Godot

The open-source Godot bridge for **WaveGraph**, node-graph game audio.

- **This repo (Apache-2.0):** the Godot addon. It plays WaveGraph sounds and music in your game, provides the emitters, and connects your project to **WaveGraph Studio** for authoring, live editing and profiling.
- **Free, closed source:** the WaveGraph runtime (the engine and nodes), WaveGraph Studio, and Studio's MCP server for controlling Studio from Claude. The addon talks to the runtime through its public C API (`include/wavegraph/wg.h`).

## What is open and what is closed

| Part | Where | License |
| --- | --- | --- |
| Godot bridge (GDExtension glue: `WaveGraph`, `WaveGraphPlayback`, `WaveGraphMusic`, `WaveGraphReference`, `WaveGraphMixer` and its resources, `WaveGraphCaptions`, the `.wavegraph` / `.wavemusic` loaders and savers, the Live Link endpoint for Studio) | `src/` | Apache-2.0 |
| Addon scripts (emitters, impact emitter, reverb zones, editor plugin) | `demo/addons/wavegraph/` | Apache-2.0 |
| Public headers: the runtime's C API and the node-pack SDK | `include/wavegraph/wg.h`, `include/wavegraph/wavegraph_sdk.h` | Apache-2.0 |
| Tests and the demo project | `demo/`, `tools/` | Apache-2.0 |
| WaveGraph runtime (graph engine, nodes, compiler, mixing, music, loudness) | `wavegraph_runtime.dll` / `libwavegraph_runtime.so` / `.dylib`, shipped as a binary | closed, free |
| WaveGraph Studio and its MCP server | separate download | closed, free |

The bridge contains no engine code. Every sound, graph edit, compile and mix goes through the runtime's C API.

## Using the addon

Copy `addons/wavegraph/` from a release (bridge and runtime binaries side by side in `bin/`) into your project and enable the plugin.

- Assign a `.wavegraph` file to any `AudioStreamPlayer` (2D/3D too). Graph inputs appear as `parameters/<name>`; fire triggers with `get_stream_playback().fire("name")` or graph-wide with `WaveGraph.fire("name")`.
- `.wavemusic` files are `WaveGraphMusic` streams: `set_state()`, `play_stinger()`, and the `beat`, `bar`, `marker`, `state_changed` signals.
- `WaveGraphMixer` (singleton) runs snapshots, duck rules, voice categories and HDR on Godot's buses.
- **Sound banks** (`.wgbank`, built with WaveGraph's bank builder for one platform and mix rate): `WaveGraph.load_bank(path)` returns `{ "res://name.wavegraph": WaveGraph }`, streams you assign to players like any graph (inputs, triggers, mixing); they have no document, so they can't be edited or live-patched. Clips can be held decoded, compressed (PCM16, ADPCM, Vorbis, Opus; decoded per voice) or streamed from the bank file. Banks are read through Godot's file access, so they work inside the exported `.pck` (export `*.wgbank` as non-resource files) or anywhere on disk. DLC: a patch bank (built with `--requires base`) loads only after its base, overrides the base's graphs and clips by name; `WaveGraph.find_bank_graph(name)` resolves a graph across the loaded banks (a patch over its base), `get_loaded_banks()` lists them, `get_bank_info(path)` reads a bank's name, version, requirements and hashes, and `load_bank_manifest(path)` loads a `wgtool bank manifest` in its load order, checking each file's hashes. `WaveGraph.get_memory_stats()` reports bytes and budgets per category (decoded, compressed, stream heads, stream buffers, readers, banks) and stream counters (starvations, refusals); `set_memory_budget()` and `set_load_policy()` set budgets and how clips without their own setting are held.
- Author in **WaveGraph Studio**: double-click a `.wavegraph` or `.wavemusic` file, use the inspector's **Open in WaveGraph Studio** button, or **Project > Tools > Open in WaveGraph Studio**. Set Studio's location in **Editor Settings > WaveGraph > Studio > Path** (or the `WAVEGRAPH_STUDIO` environment variable) if it isn't in the default install folder. The inspector shows a read-only summary of a graph (inputs, diagnostics).
- **Lip sync**: a clip's `<clip file>.wgvisemes` sidecar (made by WaveGraph Studio or `wgtool lipsync`) loads with the clip. While a voice plays it, `get_stream_playback().get_visemes()` returns the mouth for what is heard now (`viseme`, 15 `weights`, `jaw_open`, `clip_time`); `get_viseme_weights(1)` gives ARKit blendshape weights and `get_viseme_weights(2)` the five 2D shapes (rest, A, E, O, M). The `WaveGraphLipSync` node drives a `MeshInstance3D` (ARKit or `viseme_<name>` blendshapes), a `Sprite2D` (5 mouth frames) or an `AnimatedSprite2D` (animations named rest, A, E, O, M) from a player and emits `visemes_changed`. A stale sidecar (the clip changed after it was made) is reported and never used. Exported games: add `*.wgvisemes` to the export preset's non-resource filter. Demos: `demo/lipsync/lipsync_2d.tscn` and `lipsync_3d.tscn`.

If the runtime library is missing, or its API version doesn't match the bridge, the addon registers nothing and prints why.

Godot 4.8 and older: the first headless `--import` (or `--export-*`) of a project that has no `.godot` folder yet can crash as it exits, after the import finished. It's an editor bug that any newly found GDExtension can trigger (a documentation-generation call queued by loading the extension runs after the editor freed its docs), fixed upstream by godotengine/godot@d245eabd1c. Run the import a second time; from then on the extension loads at startup and the session exits cleanly.

In exported games the source `.wav` / `.ogg` files aren't on disk; the bridge decodes clips through Godot's own imported `AudioStream`s and hands the runtime PCM (`wg_host.load_clip`), so every format Godot imports works.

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

## The C API in one page

`include/wavegraph/wg.h` is plain C: opaque handles, fixed-width integers, UTF-8 text, no C++ or exceptions across it. `WG_API_VERSION` must match `wg_api_version()`; structs passed in carry `struct_size`.

- **Runtime:** `wg_runtime_create(host, mix_rate)` with a `wg_host` of callbacks (log, clip loading, sub-graph loading and saving, change notifications, node packs, captions).
- **Graphs:** `wg_graph_create`, `wg_graph_load_text`, `wg_graph_to_text`, `wg_graph_compile`, `wg_graph_diagnostics` (JSON), `wg_graph_render` (offline, seeded), `wg_graph_fire`, `wg_graph_set_inspect` (wire activity, node costs: opt-in), and `wg_graph_call(graph, method, args, result)` for the document and inspection surface (`add_node`, `connect_pins`, `get_inputs`, `get_wire_activity`, ...).
- **Voices:** `wg_voice_create/start/stop/destroy`, `wg_voice_mix` (audio thread: no allocation, locks, logging or IO), inputs by index (`wg_voice_find_input`, `wg_voice_set_input`, `wg_voice_fire`), mixing (`audibility`, `listener_distance`, virtual, refused).
- **Music:** `wg_music_*` (document and runtime state through `wg_music_call`), `wg_music_voice_*`, `wg_music_render`; beat and marker events come from `poll`.
- **Mixing:** voice registry calls through `wg_runtime_call` (`mix_set_category`, `mix_stats`, ...), `wg_duck_update`, `wg_hdr_update`, `wg_mix_blend_bus_level`.
- **Captions, audit:** `wg_caption_pop`, `wg_mix_stats_get`, `wg_audit_*`.
- **Banks, streaming, memory:** `wg_bank_load`, `wg_bank_graph` (a `wg_graph` that plays the bank's program), `wg_memory_stats_get`, `wg_memory_set_budget`, `wg_stream_configure`; a host calls `wg_stream_shutdown()` before the library goes away (the bridge does at extension shutdown).
- **Node packs:** a GDExtension pack registers a `WaveGraphPack...` singleton whose `get_wavegraph_pack()` returns the address of its `WGPack` (`include/wavegraph/wavegraph_sdk.h`); the bridge hands every such pack to the runtime (`wg_host.list_packs`).

### Typed JSON

`wg_*_call` arguments are a JSON array and results a JSON value, typed so Godot values cross unchanged: integers are numbers without a fraction or exponent, floats always have one, and other types are single-key objects: `{"$f":"nan"}`, `{"$v2":[x,y]}`, `{"$d":[k1,v1,...]}` (a dictionary with non-string keys), `{"$pi32":[...]}`, `{"$pi64":[...]}`, `{"$pf32":[...]}`, `{"$pf64":[...]}`, `{"$ps":[...]}`, `{"$pv2":[x0,y0,...]}`, `{"$pb":[...]}`.

## Tests

```bash
scons platform=windows target=template_debug testpack=yes
bash tools/run_tests.sh /path/to/godot          # every test at 44.1 and 48 kHz
bash tools/run_tests.sh /path/to/godot step28_music
```

`fresh_import` (part of a full run, or by name) imports a fresh copy of the addon into an empty project twice: the first session loads the bridge mid-scan, the second at startup. Both must print no errors and the second must exit cleanly (so must the first on Godot newer than 4.8, see the known exit crash above).

The suite runs headless through the bridge and the runtime and ends with `ALL TESTS PASSED`. With a runtime built with `-DWG_AUDIT=ON` and the bridge built with `audit=yes`, the stress, world, music and mixing tests also prove zero allocations in the audio callback (bridge glue included). `step25_node_pack` checks node packs; it also covers WaveGraph Pro when `demo/addons/wavegraph_pro` is installed.

## License

Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE). "WaveGraph" is a trademark; the license grants no rights to it (Apache-2.0, section 6).
