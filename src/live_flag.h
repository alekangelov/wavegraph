// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — "that sounded wrong": flag the moment while playing.
//
// While Live Link listens (debug games, never the editor, never a release
// export) the game keeps a rolling record of what happened to its sounds:
// posts, plays, parameter writes, fires, stops, object and listener movement,
// global states and music commands. The player presses a key (F8 by default,
// ProjectSettings wavegraph/live_link/flag_key) or game code calls
// WaveGraph.flag_moment(note), and the last 10 seconds go to WaveGraph Studio:
// the voices that were audible, with their inputs, random seed, picked clip,
// object and position, and a capture of just that window (README "Captures")
// that WaveGraph.render_capture and Studio replay. Flags made with no Studio
// connected wait in the game for one (the newest few).
//
// The record is a fixed ring filled by the hooks that also feed captures, on
// the threads that run game code. The audio thread never touches it. Events
// that leave the ring fold into what they left behind (last values, positions,
// states), so a window always starts from the right state.

#pragma once

#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <atomic>
#include <cstdint>

namespace godot {
namespace live_flag {

constexpr int32_t FLAG_VERSION = 1; // the flag_* ops of Live Link

extern std::atomic<bool> g_rolling;

inline bool rolling() {
	return g_rolling.load(std::memory_order_relaxed);
}

// Scene level: adds the project settings (flag_moments, flag_key).
void register_settings();
// Live Link started / stopped listening. start() allocates the ring.
void start();
void stop();
// Every frame, main thread: the key, and flags that are ready to go.
void frame();

// Hooks. Posted sounds, states and music arrive through live_link::record_event.
void event(const char *p_kind, const Dictionary &p_fields);
void moved(uint64_t p_object, const Vector3 &p_position);
void listener_moved(const Vector3 &p_position, const Vector3 &p_right, const Vector3 &p_up, const Vector3 &p_back);
void graph_fired(const String &p_graph, const String &p_input); // WaveGraph.fire: every voice of the graph
// Writes and fires on a posted sound: the hot path, so no Dictionary.
void posted_input(int64_t p_handle, const String &p_input, const Variant &p_value, bool p_fire);
void posted_ended(int64_t p_handle);
// Voices of AudioStreamPlayers, by graph and trace id. A write before the
// voice plays is one of its start values.
void player_created(const String &p_graph, int64_t p_trace);
void player_input(const String &p_graph, int64_t p_trace, const String &p_input, const Variant &p_value, bool p_fire, bool p_playing);
void player_ended(const String &p_graph, int64_t p_trace);

// Main thread. Flags this moment; returns its number, 0 when the record is off.
// It copies what the flag needs and returns; frame() asks the runtime for the
// sounds' details over the next frames, a thread writes the message, and
// frame() sends it.
int64_t flag(const String &p_note, const String &p_source);
// What the flag_watch op answers: version, key, window. The flags waiting for
// Studio are in it with p_take; else frame() sends them.
Dictionary watch(bool p_take);
String key_name(); // "" when no key flags

} // namespace live_flag
} // namespace godot
