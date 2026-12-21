// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — MIDI (WaveGraphMidi, WaveGraph.midi_event,
// WaveGraphMusic.play_midi) and output ports and haptics
// (WaveGraph.get_haptics). The MIDI player and the analysis live in the
// runtime (wavegraph/wg.h "MIDI", "Output ports and haptics").

#pragma once

#include "runtime_api.h"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/dictionary.hpp>

namespace godot {

// A parsed Standard MIDI File (format 0 or 1).
class WaveGraphMidi : public RefCounted {
	GDCLASS(WaveGraphMidi, RefCounted)

	wg_midi *handle = nullptr;
	String error;

protected:
	static void _bind_methods();

public:
	~WaveGraphMidi();

	static Ref<WaveGraphMidi> load(const String &p_path);
	static Ref<WaveGraphMidi> from_bytes(const PackedByteArray &p_bytes);
	Error set_data(const PackedByteArray &p_bytes);
	bool is_valid() const { return handle != nullptr; }
	String get_error() const { return error; }
	Dictionary get_info() const;
	wg_midi *get_handle() const { return handle; }

	// A WaveGraphMidi, a path or the bytes of a file.
	static Ref<WaveGraphMidi> from_variant(const Variant &p_midi);
};

} // namespace godot

namespace wgb {
// Binds WaveGraph's static MIDI and haptics methods (register_types).
void bind_midi_statics();
} // namespace wgb
