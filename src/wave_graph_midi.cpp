// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — MIDI and haptics (see wave_graph_midi.h).

#include "wave_graph_midi.h"

#include "wave_graph.h"
#include "wave_graph_music.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

namespace godot {

WaveGraphMidi::~WaveGraphMidi() {
	if (handle && wgb::runtime_loaded()) {
		wgapi.wg_midi_release(handle);
	}
	handle = nullptr;
}

Error WaveGraphMidi::set_data(const PackedByteArray &p_bytes) {
	ERR_FAIL_COND_V_MSG(!wgb::runtime_loaded(), ERR_UNAVAILABLE, "WaveGraphMidi: the runtime isn't loaded.");
	if (handle) {
		wgapi.wg_midi_release(handle);
		handle = nullptr;
	}
	wgb::Text err;
	handle = wgapi.wg_midi_load(p_bytes.ptr(), size_t(p_bytes.size()), err.get());
	error = handle ? String() : err.string();
	return handle ? OK : ERR_INVALID_DATA;
}

Ref<WaveGraphMidi> WaveGraphMidi::from_bytes(const PackedByteArray &p_bytes) {
	Ref<WaveGraphMidi> m;
	m.instantiate();
	m->set_data(p_bytes);
	return m;
}

Ref<WaveGraphMidi> WaveGraphMidi::load(const String &p_path) {
	Ref<WaveGraphMidi> m;
	m.instantiate();
	if (!FileAccess::file_exists(p_path)) {
		m->error = String("No file at ") + p_path + String(".");
		return m;
	}
	m->set_data(FileAccess::get_file_as_bytes(p_path));
	return m;
}

Ref<WaveGraphMidi> WaveGraphMidi::from_variant(const Variant &p_midi) {
	if (p_midi.get_type() == Variant::OBJECT) {
		return Ref<WaveGraphMidi>(Object::cast_to<WaveGraphMidi>(p_midi.operator Object *()));
	}
	if (p_midi.get_type() == Variant::PACKED_BYTE_ARRAY) {
		return from_bytes(p_midi);
	}
	if (p_midi.get_type() == Variant::STRING || p_midi.get_type() == Variant::STRING_NAME) {
		return load(p_midi);
	}
	return Ref<WaveGraphMidi>();
}

Dictionary WaveGraphMidi::get_info() const {
	if (!handle) {
		return Dictionary();
	}
	wgb::Text t;
	wgapi.wg_midi_info(handle, t.get());
	return wgb::decode(t.c_str());
}

void WaveGraphMidi::_bind_methods() {
	ClassDB::bind_static_method("WaveGraphMidi", D_METHOD("load", "path"), &WaveGraphMidi::load);
	ClassDB::bind_static_method("WaveGraphMidi", D_METHOD("from_bytes", "bytes"), &WaveGraphMidi::from_bytes);
	ClassDB::bind_method(D_METHOD("set_data", "bytes"), &WaveGraphMidi::set_data);
	ClassDB::bind_method(D_METHOD("is_valid"), &WaveGraphMidi::is_valid);
	ClassDB::bind_method(D_METHOD("get_error"), &WaveGraphMidi::get_error);
	ClassDB::bind_method(D_METHOD("get_info"), &WaveGraphMidi::get_info);
}

// ---------------------------------------------------------------------------
// WaveGraphMusic: MIDI tracks.

int32_t WaveGraphMusic::play_midi(const Variant &p_midi, const Ref<WaveGraph> &p_instrument, const Dictionary &p_options) {
	ERR_FAIL_NULL_V_MSG(handle, 0, "WaveGraphMusic: the runtime isn't loaded.");
	ERR_FAIL_COND_V_MSG(p_instrument.is_null() || !p_instrument->get_handle(), 0, "WaveGraphMusic.play_midi: no instrument graph.");
	const Ref<WaveGraphMidi> midi = WaveGraphMidi::from_variant(p_midi);
	ERR_FAIL_COND_V_MSG(midi.is_null() || !midi->is_valid(), 0, String("WaveGraphMusic.play_midi: ") + (midi.is_valid() ? midi->get_error() : String("pass a WaveGraphMidi, a path or the file's bytes.")));
	wgb::sync_mix_rate();
	const std::string options = wgb::encode(p_options);
	wgb::Text err;
	const int32_t id = wgapi.wg_music_play_midi(handle, midi->get_handle(), p_instrument->get_handle(), options.c_str(), err.get());
	ERR_FAIL_COND_V_MSG(id <= 0, 0, String("WaveGraphMusic.play_midi: ") + err.string());
	return id;
}

bool WaveGraphMusic::stop_midi(int32_t p_track) {
	ERR_FAIL_NULL_V(handle, false);
	return wgapi.wg_music_stop_midi(handle, p_track) == WG_OK;
}

// ---------------------------------------------------------------------------
// WaveGraph statics.

namespace {

void midi_event(int32_t p_status, int32_t p_data1, int32_t p_data2) {
	ERR_FAIL_COND_MSG(!wgb::runtime_loaded(), "WaveGraph.midi_event: the runtime isn't loaded.");
	ERR_FAIL_COND_MSG(p_status < 0x80 || p_status > 0xef, "WaveGraph.midi_event: status must be a channel message (0x80-0xEF).");
	wgapi.wg_midi_send(wgb::rt(), p_status, p_data1, p_data2);
}

void midi_note_on(int32_t p_note, int32_t p_velocity, int32_t p_channel) {
	midi_event(0x90 | ((CLAMP(p_channel, 1, 16) - 1) & 15), p_note, p_velocity);
}

void midi_note_off(int32_t p_note, int32_t p_channel) {
	midi_event(0x80 | ((CLAMP(p_channel, 1, 16) - 1) & 15), p_note, 0);
}

PackedVector2Array render_midi(const Variant &p_midi, const Ref<WaveGraph> &p_instrument, const Dictionary &p_options, double p_seconds) {
	PackedVector2Array out;
	ERR_FAIL_COND_V(!wgb::runtime_loaded(), out);
	ERR_FAIL_COND_V_MSG(p_instrument.is_null() || !p_instrument->get_handle(), out, "WaveGraph.render_midi: no instrument graph.");
	const Ref<WaveGraphMidi> midi = WaveGraphMidi::from_variant(p_midi);
	ERR_FAIL_COND_V_MSG(midi.is_null() || !midi->is_valid(), out, "WaveGraph.render_midi: not a MIDI file.");
	wgb::sync_mix_rate();
	const double rate = wgapi.wg_runtime_get_mix_rate(wgb::rt());
	const int64_t frames = int64_t(MAX(0.0, p_seconds) * rate);
	if (frames <= 0) {
		return out;
	}
	out.resize(frames);
	const std::string options = wgb::encode(p_options);
	const int64_t n = wgapi.wg_midi_render(p_instrument->get_handle(), midi->get_handle(), options.c_str(), frames, reinterpret_cast<float *>(out.ptrw()));
	out.resize(n);
	return out;
}

Dictionary get_haptics(const String &p_port) {
	Dictionary d;
	d["strong"] = 0.0;
	d["weak"] = 0.0;
	d["frequency"] = 0.0;
	d["active"] = false;
	if (!wgb::runtime_loaded()) {
		return d;
	}
	wg_haptics_frame f = {};
	const CharString port = p_port.utf8();
	if (wgapi.wg_haptics_read(wgb::rt(), port.get_data(), &f) == WG_OK) {
		d["strong"] = double(f.strong);
		d["weak"] = double(f.weak);
		d["frequency"] = double(f.frequency);
		d["active"] = f.active != 0;
	}
	return d;
}

PackedStringArray get_output_ports() {
	PackedStringArray out;
	if (!wgb::runtime_loaded()) {
		return out;
	}
	wgb::Text t;
	wgapi.wg_ports_list(wgb::rt(), t.get());
	const Array a = wgb::decode(t.c_str());
	for (int64_t i = 0; i < a.size(); i++) {
		out.push_back(a[i]);
	}
	return out;
}

} // namespace

} // namespace godot

namespace wgb {

using namespace godot;

void bind_midi_statics() {
	ClassDB::bind_static_method("WaveGraph", D_METHOD("midi_event", "status", "data1", "data2"), &midi_event);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("midi_note_on", "note", "velocity", "channel"), &midi_note_on, DEFVAL(100), DEFVAL(1));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("midi_note_off", "note", "channel"), &midi_note_off, DEFVAL(1));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("render_midi", "midi", "instrument", "options", "seconds"), &render_midi, DEFVAL(Dictionary()), DEFVAL(10.0));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_haptics", "port"), &get_haptics, DEFVAL("haptics"));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_output_ports"), &get_output_ports);
}

} // namespace wgb
