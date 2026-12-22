// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — what the runtime asks of Godot (wg_host): clips
// decoded by Godot's own AudioStream playback, sub-graphs through the
// ResourceLoader, logging, change notifications and node packs.

#pragma once

#include "runtime_api.h"

#include <godot_cpp/classes/audio_stream.hpp>

namespace wgb {

wg_host make_host();

// Renders p_stream at p_mix_rate with Godot's own decoder (every format the
// engine imports works, also in exported games where the source files are
// gone). Returns a new clip reference, or null with r_error.
wg_clip *prepare_clip(const godot::Ref<godot::AudioStream> &p_stream, double p_mix_rate, godot::String &r_error);

// Attaches <p_path>.wgvisemes (lip sync) to a clip just loaded from p_path,
// when the sidecar exists; a stale or broken one is reported, never used.
void attach_visemes(wg_clip *p_clip, const godot::String &p_path);

// An audio file that isn't an imported resource: a sample referenced in
// place from outside the project (WaveGraph Studio's Samples panel), or a raw
// file the export plugin packed into the game. WAV, Ogg Vorbis and MP3 decode
// with Godot's runtime loaders; FLAC has none (import it instead).
godot::Ref<godot::AudioStream> load_raw_audio(const godot::String &p_path, godot::String &r_error);

// Keeps sub-graph resources loaded for the runtime (they stay in the cache
// the way a parent's dependency kept them before). Cleared at shutdown.
void clear_host_cache();

} // namespace wgb
