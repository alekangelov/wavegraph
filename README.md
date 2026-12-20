# WaveGraph for Godot

The open-source Godot bridge for **WaveGraph**, node-graph game audio.

- **This repo (Apache-2.0):** the Godot addon. It plays WaveGraph sounds and music in your game, provides the emitters, and connects your project to **WaveGraph Studio** for authoring, live editing and profiling.
- **Free, closed source:** the WaveGraph runtime (the engine and nodes), WaveGraph Studio, and Studio's MCP server for controlling Studio from Claude. The addon talks to the runtime through its public C API (`include/wavegraph/wg.h`).

Work in progress: the bridge is being built in this repo now.

## License

Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE). "WaveGraph" is a trademark; the license grants no rights to it (Apache-2.0, section 6).
