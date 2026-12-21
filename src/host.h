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

// Keeps sub-graph resources loaded for the runtime (they stay in the cache
// the way a parent's dependency kept them before). Cleared at shutdown.
void clear_host_cache();

} // namespace wgb
