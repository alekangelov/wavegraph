// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — live link between the editor and a game run from it.
//
// In a debug game started from the editor, WaveGraph registers a "wavegraph"
// message capture with the remote debugger:
//   wavegraph:update [path, text]   replaces the document of the loaded graph
//                                   at path; new voices use it, playing ones
//                                   finish on the old program.
//   wavegraph:record_start [max]    starts recording parameter writes, fire()
//                                   calls and plays of every graph.
//   wavegraph:record_stop []        stops and sends wavegraph:recording [dict]
//                                   (a capture: README "Captures").
// Release builds (no DEBUG_ENABLED) never register anything, and outside the
// editor the static entry points (apply_live_update, live_message,
// live_record_start) do nothing there and report it. Recording runs
// on the thread that sets parameters (game code), never in the audio callback.

#pragma once

#include "live_flag.h"

#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <atomic>

namespace godot {
namespace live_link {

extern std::atomic<bool> g_recording;

inline bool recording() {
	return g_recording.load(std::memory_order_relaxed);
}
// Something wants the events: a capture, or the rolling record of live_flag.h.
// record_event, record_moved and record_listener_moved feed both.
inline bool tracking() {
	return recording() || live_flag::rolling();
}

// Main thread: registers the debugger capture once, in debug games run from the editor.
void ensure_registered();
void shutdown();
void record(const String &p_graph, const char *p_kind, const String &p_input, const Variant &p_value);
// Captures (README "Captures"): an event with its own fields (graph, voice,
// object, input, value, position, music, group, ...). p_kind is a literal.
void record_event(const char *p_kind, const Dictionary &p_fields);
// True (and remembered) when a capture is recording and an object or the
// listener moved since its last recorded transform: record a "transform" /
// "listener" event then.
bool record_moved(uint64_t p_object, const Vector3 &p_position);
bool record_listener_moved(const Vector3 &p_position, const Vector3 &p_right, const Vector3 &p_up, const Vector3 &p_back);
bool start(int32_t p_max_events); // false (and nothing recorded) in release exports
// stop() reports "dropped": events overwritten because the ring was full.
Dictionary stop();
int32_t apply_update(const String &p_path, const String &p_text);
bool handle_message(const String &p_message, const Array &p_data);

// Live Link over TCP (live_server.h) keeps a patch per path, so a graph the
// game loads later (or reloads) starts from the edited document too.
// update() returns {state: "patched" | "pending" | "refused", error, ...}:
// patched = a loaded graph took it, pending = kept until the game loads the
// graph, refused = it doesn't parse or compile (the game keeps the old one).
Dictionary update(const String &p_path, const String &p_text); // main thread
// Drops the patch of p_path ("" = every patch) and reloads loaded graphs from
// their files. Returns the paths it reverted.
Array revert(const String &p_path); // main thread
// Loader hooks (any thread): the patched text for a path being loaded, and
// a note that the path was loaded (for the list of loaded graphs).
bool patched_text(const String &p_path, String &r_text);
void note_loaded(const String &p_path);
// Main thread: paths of graphs loaded and still in the resource cache, and
// {path: "patched" | "pending"} for every patch.
Array loaded_paths();
Dictionary patch_states();

} // namespace live_link
} // namespace godot
