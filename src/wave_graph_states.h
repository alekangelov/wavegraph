// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — global states, switch groups and global parameters.
//
// The WaveGraphStates singleton is the game's handle on the runtime's
// project-wide store (wavegraph/wg.h "Global states and parameters"): set a
// state group ("combat" -> "on") or a global parameter ("intensity" -> 0.8)
// once, and every graph (Global State / Global Parameter nodes) and every
// music that follows the group hears it. The project's definitions (groups,
// states, defaults, per-group transitions, parameter ranges and smoothing)
// load from the project setting wavegraph/states/definitions (a JSON file,
// res://wavegraph_states.json by default) when the extension starts.
// WaveGraph.set_state() and friends are static shortcuts to this singleton.
//
// Signals: state_changed(group, state, previous) and
// global_parameter_changed(name, value), for every change, including those
// pushed from WaveGraph Studio over Live Link.

#pragma once

#include "runtime_api.h"

#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <cstdint>

namespace godot {

class WaveGraphStates : public Object {
	GDCLASS(WaveGraphStates, Object)

	static WaveGraphStates *singleton;
	uint64_t seen_changes = 0;
	Dictionary last; // the snapshot the signals were last emitted for
	String loaded_path;
	String load_error;

protected:
	static void _bind_methods();

public:
	static WaveGraphStates *get_singleton() { return singleton; }
	static void create_singleton();
	static void free_singleton();
	static void register_settings();
	// Main thread, every frame: emits the signals for changes made elsewhere.
	static void frame();

	bool set_state(const String &p_group, const String &p_state);
	String get_state(const String &p_group) const;
	void set_global_parameter(const String &p_name, double p_value);
	double get_global_parameter(const String &p_name) const;
	// { groups: { name: { state, previous, states, defined, generation } },
	//   parameters: { name: { value, min, max, default, defined } } }
	Dictionary get_snapshot() const;
	PackedStringArray get_groups() const;
	PackedStringArray get_group_states(const String &p_group) const;
	PackedStringArray get_global_parameters() const;
	void reset();

	// Definitions: a states file (JSON) or its text.
	Error load_definitions(const String &p_path, bool p_reset = false);
	Error load_definitions_text(const String &p_text, bool p_reset = false);
	String get_definitions_text() const;
	String get_loaded_path() const { return loaded_path; }
	String get_load_error() const { return load_error; }

	// Emits signals for whatever changed since the last call.
	void poll();
};

} // namespace godot
