// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — the WaveGraph resource and its playback, forwarded
// to the WaveGraph runtime.

#include "wave_graph.h"
#include "wave_graph_dialogue.h"

#include "audit.h"
#include "live_link.h"
#include "live_server.h"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>

using namespace godot;

namespace {

std::map<wg_graph *, WaveGraph *> &graphs_by_handle() {
	static std::map<wg_graph *, WaveGraph *> map;
	return map;
}

// Visits every string in a Variant tree; replaces it with the callback's result.
Variant map_strings(const Variant &p_value, const std::function<String(const String &)> &p_fn) {
	switch (p_value.get_type()) {
		case Variant::STRING:
			return p_fn(p_value);
		case Variant::ARRAY: {
			Array in = p_value;
			Array out;
			for (int64_t i = 0; i < in.size(); i++) {
				out.push_back(map_strings(in[i], p_fn));
			}
			return out;
		}
		case Variant::DICTIONARY: {
			Dictionary in = p_value;
			Dictionary out;
			Array keys = in.keys();
			for (int64_t i = 0; i < keys.size(); i++) {
				const Variant key = keys[i].get_type() == Variant::STRING ? Variant(p_fn(keys[i])) : keys[i];
				out[key] = map_strings(in[keys[i]], p_fn);
			}
			return out;
		}
		default:
			return p_value;
	}
}

static_assert(sizeof(AudioFrame) == sizeof(float) * 2, "AudioFrame must be two floats");
static_assert(sizeof(Vector2) == sizeof(float) * 2, "Vector2 must be two floats (single-precision Godot)");

} // namespace

// ---------------------------------------------------------------------------
// WaveGraphPlayback

WaveGraphPlayback::~WaveGraphPlayback() {
	if (voice) {
		if (live_flag::rolling() && stream.is_valid()) {
			live_flag::player_ended(stream->get_path(), wgapi.wg_voice_trace_id(voice));
		}
		wgapi.wg_voice_destroy(voice);
		voice = nullptr;
	}
}

void WaveGraphPlayback::_start(double p_from_pos) {
	if (voice) {
		wgapi.wg_voice_start(voice);
	}
}

void WaveGraphPlayback::_stop() {
	if (voice) {
		wgapi.wg_voice_stop(voice);
	}
}

bool WaveGraphPlayback::_is_playing() const {
	return voice && wgapi.wg_voice_is_playing(voice);
}

int32_t WaveGraphPlayback::_get_loop_count() const {
	return 0;
}

double WaveGraphPlayback::_get_playback_position() const {
	return voice ? wgapi.wg_voice_position(voice) : 0.0;
}

void WaveGraphPlayback::_seek(double p_position) {
	// A graph is event-driven: there is no single timeline to seek in.
}

int32_t WaveGraphPlayback::_mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) {
	wgb::AuditScope audit;
	if (!voice) {
		return 0;
	}
	return wgapi.wg_voice_mix(voice, reinterpret_cast<float *>(p_buffer), p_frames, p_rate_scale);
}

void WaveGraphPlayback::_set_parameter(const StringName &p_name, const Variant &p_value) {
	if (!voice || !wgapi.wg_voice_is_valid(voice)) {
		return;
	}
	const CharString name = String(p_name).utf8();
	const int32_t i = wgapi.wg_voice_find_input(voice, name.get_data());
	if (i < 0) {
		return;
	}
	const bool trigger = wgapi.wg_voice_input_type(voice, i) == WG_INPUT_TRIGGER;
	if (live_link::recording() && stream.is_valid()) {
		live_link::record(stream->get_path(), trigger ? "fire" : "set", String(p_name), p_value);
	}
	if (live_flag::rolling() && stream.is_valid() && (!trigger || bool(p_value))) {
		live_flag::player_input(stream->get_path(), wgapi.wg_voice_trace_id(voice), String(p_name), p_value, trigger, wgapi.wg_voice_is_playing(voice) != 0);
	}
	double v = 0.0;
	if (p_value.get_type() == Variant::BOOL) {
		v = bool(p_value) ? 1.0 : 0.0;
	} else if (trigger) {
		v = bool(p_value) ? 1.0 : 0.0;
	} else {
		v = double(p_value);
		if (wgapi.wg_voice_input_type(voice, i) == WG_INPUT_BOOL) {
			v = bool(p_value) ? 1.0 : 0.0;
		}
	}
	wgapi.wg_voice_set_input(voice, i, v);
}

Variant WaveGraphPlayback::_get_parameter(const StringName &p_name) const {
	if (!voice || !wgapi.wg_voice_is_valid(voice)) {
		return Variant();
	}
	const CharString name = String(p_name).utf8();
	const int32_t i = wgapi.wg_voice_find_input(voice, name.get_data());
	if (i < 0) {
		return Variant();
	}
	return double(float(wgapi.wg_voice_get_input(voice, i)));
}

void WaveGraphPlayback::fire(const String &p_input) {
	if (!voice || !wgapi.wg_voice_is_valid(voice)) {
		return;
	}
	const CharString name = p_input.utf8();
	const int32_t i = wgapi.wg_voice_find_input(voice, name.get_data());
	ERR_FAIL_COND_MSG(i < 0, String("This graph has no trigger input named \"") + p_input + String("\"."));
	ERR_FAIL_COND_MSG(wgapi.wg_voice_input_type(voice, i) != WG_INPUT_TRIGGER, String("Input \"") + p_input + String("\" isn't a trigger: set it with parameters/") + p_input + String("."));
	if (live_link::recording() && stream.is_valid()) {
		live_link::record(stream->get_path(), "fire", p_input, true);
	}
	if (live_flag::rolling() && stream.is_valid()) {
		live_flag::player_input(stream->get_path(), wgapi.wg_voice_trace_id(voice), p_input, true, true, wgapi.wg_voice_is_playing(voice) != 0);
	}
	wgapi.wg_voice_fire(voice, i);
}

void WaveGraphPlayback::set_audibility(float p_linear) {
	if (voice) {
		wgapi.wg_voice_set_audibility(voice, p_linear);
	}
}

float WaveGraphPlayback::get_audibility() const {
	return voice ? wgapi.wg_voice_get_audibility(voice) : 1.0f;
}

void WaveGraphPlayback::set_listener_distance(float p_distance) {
	if (voice) {
		wgapi.wg_voice_set_listener_distance(voice, p_distance);
	}
}

float WaveGraphPlayback::get_listener_distance() const {
	return voice ? wgapi.wg_voice_get_listener_distance(voice) : 0.0f;
}

bool WaveGraphPlayback::is_virtual() const {
	return voice && wgapi.wg_voice_is_virtual(voice);
}

bool WaveGraphPlayback::was_refused() const {
	return voice && wgapi.wg_voice_was_refused(voice);
}

String WaveGraphPlayback::get_category() const {
	if (!voice) {
		return String();
	}
	wgb::Text t;
	wgapi.wg_voice_category(voice, t.get());
	return t.string();
}

int32_t WaveGraphPlayback::get_priority() const {
	return voice ? wgapi.wg_voice_priority(voice) : 0;
}

bool WaveGraphPlayback::read_visemes(wg_visemes &r_out) const {
	r_out = wg_visemes();
	r_out.struct_size = sizeof(wg_visemes);
	// What is audible now was mixed output_latency ago; the voice published
	// its playhead at the end of its last mix.
	// The time since that mix is capped at 50 ms: a stalled audio thread
	// would otherwise run the mouth ahead of the sound, then jump back.
	AudioServer *as = AudioServer::get_singleton();
	const double since = std::min(as->get_time_since_last_mix(), 0.05);
	const double ahead = since - as->get_output_latency();
	return voice && wgapi.wg_voice_get_visemes(voice, ahead, &r_out) != 0;
}

Dictionary WaveGraphPlayback::get_visemes() const {
	wg_visemes v;
	const bool active = read_visemes(v);
	PackedFloat32Array w;
	w.resize(WG_VISEME_COUNT);
	for (int i = 0; i < WG_VISEME_COUNT; i++) {
		w.set(i, v.weights[i]);
	}
	Dictionary d;
	d["active"] = active;
	d["viseme"] = String(wgapi.wg_viseme_name(WG_VISEME_SET_STANDARD, v.viseme));
	d["weights"] = w;
	d["jaw_open"] = v.jaw_open;
	d["clip_time"] = v.clip_time;
	return d;
}

PackedFloat32Array WaveGraphPlayback::get_viseme_weights(int32_t p_set) const {
	wg_visemes v;
	read_visemes(v);
	PackedFloat32Array out;
	const int32_t n = wgapi.wg_viseme_set_size(p_set);
	out.resize(n);
	if (n > 0) {
		wgapi.wg_visemes_map(&v, p_set, out.ptrw(), n);
	}
	return out;
}

void WaveGraphPlayback::_bind_methods() {
	ClassDB::bind_method(D_METHOD("fire", "input"), &WaveGraphPlayback::fire);
	ClassDB::bind_method(D_METHOD("set_audibility", "linear"), &WaveGraphPlayback::set_audibility);
	ClassDB::bind_method(D_METHOD("get_audibility"), &WaveGraphPlayback::get_audibility);
	ClassDB::bind_method(D_METHOD("set_listener_distance", "distance"), &WaveGraphPlayback::set_listener_distance);
	ClassDB::bind_method(D_METHOD("get_listener_distance"), &WaveGraphPlayback::get_listener_distance);
	ClassDB::bind_method(D_METHOD("is_virtual"), &WaveGraphPlayback::is_virtual);
	ClassDB::bind_method(D_METHOD("was_refused"), &WaveGraphPlayback::was_refused);
	ClassDB::bind_method(D_METHOD("get_category"), &WaveGraphPlayback::get_category);
	ClassDB::bind_method(D_METHOD("get_priority"), &WaveGraphPlayback::get_priority);
	ClassDB::bind_method(D_METHOD("get_visemes"), &WaveGraphPlayback::get_visemes);
	ClassDB::bind_method(D_METHOD("get_viseme_weights", "set"), &WaveGraphPlayback::get_viseme_weights, DEFVAL(0));
}

// ---------------------------------------------------------------------------
// WaveGraph

WaveGraph::WaveGraph() {
	if (wgb::runtime_loaded()) {
		handle = wgapi.wg_graph_create(wgb::rt(), static_cast<Object *>(this));
		graphs_by_handle()[handle] = this;
	}
}

WaveGraph::~WaveGraph() {
	if (handle) {
		graphs_by_handle().erase(handle);
		wgapi.wg_graph_detach(handle);
		wgapi.wg_graph_release(handle);
		handle = nullptr;
	}
}

WaveGraph *WaveGraph::from_handle(wg_graph *p_handle) {
	auto it = graphs_by_handle().find(p_handle);
	return it == graphs_by_handle().end() ? nullptr : it->second;
}

void WaveGraph::_adopt(wg_graph *p_handle) {
	if (handle) {
		graphs_by_handle().erase(handle);
		wgapi.wg_graph_detach(handle);
		wgapi.wg_graph_release(handle);
	}
	handle = p_handle;
	if (handle) {
		graphs_by_handle()[handle] = this;
	}
}

void WaveGraph::_sync() const {
	wgb::sync_mix_rate();
	const CharString path = get_path().utf8();
	wgapi.wg_graph_set_path(handle, path.get_data());
}

Variant WaveGraph::call_runtime(const char *p_method, const Array &p_args) const {
	ERR_FAIL_NULL_V_MSG(handle, Variant(), "WaveGraph: the runtime isn't loaded.");
	_sync();
	wgb::Text out;
	const std::string a = wgb::encode(p_args);
	const int32_t err = wgapi.wg_graph_call(handle, p_method, a.c_str(), out.get());
	ERR_FAIL_COND_V_MSG(err != WG_OK, Variant(), String("WaveGraph runtime: ") + p_method + String(" failed (") + String::num_int64(err) + String(")."));
	return wgb::decode(out.c_str());
}

using wgb::args;

int32_t WaveGraph::add_node(const String &p_type, const Vector2 &p_position) {
	return call_runtime("add_node", args(p_type, p_position));
}

void WaveGraph::remove_node(int32_t p_id) {
	call_runtime("remove_node", args(p_id));
}

bool WaveGraph::has_node(int32_t p_id) const {
	return call_runtime("has_node", args(p_id));
}

PackedInt32Array WaveGraph::get_node_ids() const {
	return call_runtime("get_node_ids");
}

Dictionary WaveGraph::get_node(int32_t p_id) const {
	return call_runtime("get_node", args(p_id));
}

void WaveGraph::set_node_position(int32_t p_id, const Vector2 &p_position) {
	call_runtime("set_node_position", args(p_id, p_position));
}

void WaveGraph::set_node_property(int32_t p_id, const String &p_key, const Variant &p_value) {
	call_runtime("set_node_property", args(p_id, p_key, p_value));
}

Variant WaveGraph::get_node_property(int32_t p_id, const String &p_key) const {
	return call_runtime("get_node_property", args(p_id, p_key));
}

bool WaveGraph::restore_node(const Dictionary &p_node) {
	return call_runtime("restore_node", args(p_node));
}

String WaveGraph::connect_pins(int32_t p_from, const String &p_from_pin, int32_t p_to, const String &p_to_pin) {
	return call_runtime("connect_pins", args(p_from, p_from_pin, p_to, p_to_pin));
}

void WaveGraph::disconnect_pins(int32_t p_from, const String &p_from_pin, int32_t p_to, const String &p_to_pin) {
	call_runtime("disconnect_pins", args(p_from, p_from_pin, p_to, p_to_pin));
}

Array WaveGraph::get_connections() const {
	return call_runtime("get_connections");
}

String WaveGraph::can_connect(int32_t p_from, const String &p_from_pin, int32_t p_to, const String &p_to_pin) const {
	return call_runtime("can_connect", args(p_from, p_from_pin, p_to, p_to_pin));
}

int32_t WaveGraph::add_input(const String &p_name, const String &p_type, const String &p_mode) {
	return call_runtime("add_input", args(p_name, p_type, p_mode));
}

void WaveGraph::remove_input(const String &p_name) {
	call_runtime("remove_input", args(p_name));
}

bool WaveGraph::rename_input(const String &p_old, const String &p_new) {
	return call_runtime("rename_input", args(p_old, p_new));
}

void WaveGraph::set_input_property(const String &p_name, const String &p_key, const Variant &p_value) {
	call_runtime("set_input_property", args(p_name, p_key, p_value));
}

Array WaveGraph::get_inputs() const {
	return call_runtime("get_inputs");
}

bool WaveGraph::compile() {
	return call_runtime("compile");
}

Array WaveGraph::get_diagnostics() const {
	return call_runtime("get_diagnostics");
}

bool WaveGraph::is_playable() const {
	return call_runtime("is_playable");
}

int64_t WaveGraph::get_revision() const {
	return call_runtime("get_revision");
}

PackedStringArray WaveGraph::get_clip_paths() const {
	return call_runtime("get_clip_paths");
}

Dictionary WaveGraph::get_node_pins(int32_t p_id) const {
	return call_runtime("get_node_pins", args(p_id));
}

int32_t WaveGraph::make_subgraph(const PackedInt32Array &p_ids, const String &p_path) {
	return call_runtime("make_subgraph", args(p_ids, p_path));
}

bool WaveGraph::rename_subgraph_pin(int32_t p_node, const String &p_old, const String &p_new) {
	return call_runtime("rename_subgraph_pin", args(p_node, p_old, p_new));
}

int32_t WaveGraph::update_subgraph_pin_references(const String &p_path, const String &p_old, const String &p_new) {
	return call_runtime("update_subgraph_pin_references", args(p_path, p_old, p_new));
}

String WaveGraph::to_text() const {
	ERR_FAIL_NULL_V(handle, String());
	wgb::Text t;
	wgapi.wg_graph_to_text(handle, t.get());
	return t.string();
}

Error WaveGraph::from_text(const String &p_text) {
	return wgb::to_error(int64_t(call_runtime("from_text", args(p_text))));
}

void WaveGraph::set_document(const String &p_text) {
	call_runtime("set_document", args(p_text));
}

String WaveGraph::get_document() const {
	return to_text();
}

void WaveGraph::set_extra(const String &p_key, const Variant &p_value) {
	call_runtime("set_extra", args(p_key, p_value));
}

Variant WaveGraph::get_extra(const String &p_key, const Variant &p_default) const {
	return call_runtime("get_extra", args(p_key, p_default));
}

void WaveGraph::set_random_seed(int64_t p_seed) {
	call_runtime("set_random_seed", args(p_seed));
}

int64_t WaveGraph::get_random_seed() const {
	return call_runtime("get_random_seed");
}

void WaveGraph::reset_random() {
	call_runtime("reset_random");
}

void WaveGraph::set_block_size(int32_t p_frames) {
	call_runtime("set_block_size", args(p_frames));
}

int32_t WaveGraph::get_block_size() const {
	return call_runtime("get_block_size");
}

void WaveGraph::set_category(const String &p_category) {
	call_runtime("set_category", args(p_category));
}

String WaveGraph::get_category() const {
	return call_runtime("get_category");
}

void WaveGraph::set_priority(int32_t p_priority) {
	call_runtime("set_priority", args(p_priority));
}

int32_t WaveGraph::get_priority() const {
	return call_runtime("get_priority");
}

void WaveGraph::set_virtualize(bool p_enabled) {
	call_runtime("set_virtualize", args(p_enabled));
}

bool WaveGraph::get_virtualize() const {
	return call_runtime("get_virtualize");
}

Dictionary WaveGraph::measure_loudness(const String &p_path) {
	return wgb::runtime_call("measure_loudness", args(p_path));
}

void WaveGraph::set_inspect(bool p_enabled) {
	if (handle) {
		wgapi.wg_graph_set_inspect(handle, p_enabled ? 1 : 0);
	}
}

bool WaveGraph::get_inspect() const {
	return call_runtime("get_inspect");
}

Dictionary WaveGraph::get_wire_activity() const {
	return call_runtime("get_wire_activity");
}

std::string WaveGraph::get_voice_trace_text(int64_t p_from, int64_t p_count) const {
	wgb::Text out;
	const std::string args = "[" + std::to_string(p_from) + "," + std::to_string(p_count) + "]";
	if (!handle || wgapi.wg_graph_call(handle, "get_voice_trace", args.c_str(), out.get()) != WG_OK) {
		return std::string();
	}
	return out.c_str();
}

Array WaveGraph::get_voice_trace() const {
	return call_runtime("get_voice_trace");
}

Dictionary WaveGraph::get_pin_values() const {
	return call_runtime("get_pin_values");
}

void WaveGraph::fire(const String &p_input) {
	ERR_FAIL_NULL(handle);
	_sync();
	const CharString name = p_input.utf8();
	if (wgapi.wg_graph_fire(handle, name.get_data()) == WG_OK && live_link::tracking()) {
		live_link::record(get_path(), "fire", p_input, true);
		if (live_flag::rolling()) {
			live_flag::graph_fired(get_path(), p_input);
		}
	}
}

PackedFloat32Array WaveGraph::get_scope(int32_t p_frames) const {
	return call_runtime("get_scope", args(p_frames));
}

PackedFloat32Array WaveGraph::get_clip_peaks(const String &p_path, int32_t p_buckets) {
	return wgb::runtime_call("get_clip_peaks", args(p_path, p_buckets));
}

PackedVector2Array WaveGraph::render_voice(const Dictionary &p_inputs, int64_t p_max_frames, const Array &p_changes, int64_t p_seed) {
	PackedVector2Array out;
	ERR_FAIL_NULL_V(handle, out);
	live_link::ensure_registered();
	if (live_link::recording()) {
		live_link::record(get_path(), "play", String(), Variant());
	}
	if (p_max_frames <= 0) {
		return out;
	}
	_sync();
	out.resize(p_max_frames);
	const std::string inputs = wgb::encode(p_inputs);
	const std::string changes = wgb::encode(p_changes);
	const int64_t n = wgapi.wg_graph_render(handle, inputs.c_str(), changes.c_str(), p_max_frames, p_seed, reinterpret_cast<float *>(out.ptrw()));
	out.resize(n);
	return out;
}

PackedByteArray WaveGraph::encode_wav(const PackedVector2Array &p_frames, int32_t p_mix_rate, int32_t p_bits) {
	const int32_t bits = (p_bits == 24 || p_bits == 32) ? p_bits : 16;
	const int32_t bytes = bits / 8;
	const int64_t frames = p_frames.size();
	const uint32_t data_size = uint32_t(frames * 2 * bytes);
	PackedByteArray out;
	out.resize(44 + int64_t(data_size));
	uint8_t *w = out.ptrw();
	size_t pos = 0;
	auto put = [&](uint32_t v, int n) {
		for (int i = 0; i < n; i++) {
			w[pos++] = uint8_t((v >> (8 * i)) & 0xFF);
		}
	};
	auto tag = [&](const char *t) {
		for (int i = 0; i < 4; i++) {
			w[pos++] = uint8_t(t[i]);
		}
	};
	tag("RIFF");
	put(36 + data_size, 4);
	tag("WAVE");
	tag("fmt ");
	put(16, 4);
	put(bits == 32 ? 3 : 1, 2); // 3: IEEE float, 1: PCM
	put(2, 2);
	put(uint32_t(p_mix_rate), 4);
	put(uint32_t(p_mix_rate * 2 * bytes), 4);
	put(uint32_t(2 * bytes), 2);
	put(uint32_t(bits), 2);
	tag("data");
	put(data_size, 4);
	const Vector2 *src = p_frames.ptr();
	for (int64_t i = 0; i < frames; i++) {
		for (int c = 0; c < 2; c++) {
			const float v = c == 0 ? src[i].x : src[i].y;
			if (bits == 32) {
				uint32_t u;
				std::memcpy(&u, &v, 4);
				put(u, 4);
			} else {
				const double scale = bits == 16 ? 32767.0 : 8388607.0;
				const int32_t q = int32_t(std::lround(std::clamp(double(v), -1.0, 1.0) * scale));
				put(uint32_t(q), bytes);
			}
		}
	}
	return out;
}

Ref<AudioStreamWAV> WaveGraph::frames_to_stream(const PackedVector2Array &p_frames) {
	Ref<AudioStreamWAV> wav;
	wav.instantiate();
	wav->set_format(AudioStreamWAV::FORMAT_16_BITS);
	wav->set_stereo(true);
	wav->set_mix_rate(int32_t(AudioServer::get_singleton()->get_mix_rate()));
	const PackedByteArray data = encode_wav(p_frames, wav->get_mix_rate(), 16);
	wav->set_data(data.slice(44));
	return wav;
}

PackedFloat32Array WaveGraph::get_frame_peaks(const PackedVector2Array &p_frames, int32_t p_buckets) {
	PackedFloat32Array out;
	const int64_t n = p_frames.size();
	if (p_buckets <= 0) {
		return out;
	}
	out.resize(p_buckets);
	float *w = out.ptrw();
	const Vector2 *src = p_frames.ptr();
	for (int32_t b = 0; b < p_buckets; b++) {
		const int64_t from = n * b / p_buckets;
		const int64_t to = n * (b + 1) / p_buckets;
		float peak = 0.0f;
		for (int64_t i = from; i < to; i++) {
			peak = std::max(peak, std::max(std::fabs(src[i].x), std::fabs(src[i].y)));
		}
		w[b] = peak;
	}
	return out;
}

Error WaveGraph::bounce(const String &p_path, const Dictionary &p_inputs, double p_seconds, const Array &p_changes, int64_t p_seed, int32_t p_bits) {
	ERR_FAIL_COND_V_MSG(!is_playable(), ERR_UNCONFIGURED, "The graph can't play, so it can't be bounced.");
	ERR_FAIL_COND_V_MSG(p_seconds <= 0.0, ERR_INVALID_PARAMETER, "Bounce length must be above zero.");
	const int32_t rate = int32_t(double(call_runtime("get_compiled_rate")));
	const PackedVector2Array frames = render_voice(p_inputs, int64_t(p_seconds * double(rate)), p_changes, p_seed);
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::WRITE);
	ERR_FAIL_COND_V_MSG(f.is_null(), ERR_CANT_OPEN, String("Can't write ") + p_path);
	f->store_buffer(encode_wav(frames, rate, p_bits));
	f->close();
	return OK;
}

Dictionary WaveGraph::get_node_costs() const {
	return call_runtime("get_node_costs");
}

void WaveGraph::reset_node_costs() {
	call_runtime("reset_node_costs");
}

double WaveGraph::get_clip_length(const String &p_path) {
	return wgb::runtime_call("get_clip_length", args(p_path));
}

void WaveGraph::clear_clip_cache() {
	if (wgb::runtime_loaded()) {
		wgapi.wg_runtime_clear_clip_cache(wgb::rt());
	}
}

int32_t WaveGraph::_get_clip_cache_size() const {
	return call_runtime("_get_clip_cache_size");
}

int64_t WaveGraph::_sdk_test_pack(const String &p_action) {
	return wgb::runtime_call("_sdk_test_pack", args(p_action));
}

double WaveGraph::find_zero_crossing(const String &p_path, double p_seconds, int32_t p_direction) {
	return wgb::runtime_call("find_zero_crossing", args(p_path, p_seconds, p_direction));
}

PackedInt32Array WaveGraph::euclidean_pattern(int32_t p_pulses, int32_t p_steps, int32_t p_rotation) {
	return wgb::runtime_call("euclidean_pattern", args(p_pulses, p_steps, p_rotation));
}

void WaveGraph::clear_voice_trace() {
	call_runtime("clear_voice_trace");
}

Array WaveGraph::get_node_catalog() {
	return wgb::runtime_call("get_node_catalog");
}

Array WaveGraph::get_node_packs() {
	return wgb::runtime_call("get_node_packs");
}

Dictionary WaveGraph::get_mix_stats() {
	Dictionary d;
	if (!wgb::runtime_loaded()) {
		return d;
	}
	wg_mix_stats s = {};
	wgapi.wg_mix_stats_get(&s);
	d["audit"] = wgapi.wg_audit_enabled() != 0 && wgb::bridge_audit_enabled();
	d["calls"] = int64_t(s.calls);
	d["frames"] = int64_t(s.frames);
	d["seconds_total"] = double(s.ns_total) * 1e-9;
	d["max_call_us"] = double(s.ns_max) * 1e-3;
	d["allocations"] = int64_t(s.allocations);
	return d;
}

void WaveGraph::reset_mix_stats() {
	if (wgb::runtime_loaded()) {
		wgapi.wg_mix_stats_reset();
	}
}

int64_t WaveGraph::post_dialogue(const String &p_id, Object *p_node) {
	WaveGraphDialogue *d = WaveGraphDialogue::get_singleton();
	ERR_FAIL_NULL_V_MSG(d, 0, "WaveGraph: the runtime isn't loaded.");
	return d->post(p_id, p_node);
}

// WaveGraph::load_bank and the other bank calls: wave_graph_banks.cpp.

Dictionary WaveGraph::get_memory_stats() {
	if (!wgb::runtime_loaded()) {
		return Dictionary();
	}
	return wgb::runtime_call("memory_stats");
}

void WaveGraph::reset_memory_stats() {
	if (wgb::runtime_loaded()) {
		wgapi.wg_memory_stats_reset();
	}
}

void WaveGraph::set_memory_budget(const String &p_category, int64_t p_bytes) {
	static const char *names[WG_MEM_COUNT] = { "decoded", "compressed", "stream_resident", "stream_buffers", "readers", "bank" };
	ERR_FAIL_COND(!wgb::runtime_loaded());
	for (int32_t c = 0; c < WG_MEM_COUNT; c++) {
		if (p_category == names[c]) {
			wgapi.wg_memory_set_budget(c, p_bytes);
			return;
		}
	}
	ERR_FAIL_MSG(String("WaveGraph: unknown memory category \"") + p_category + String("\" (decoded, compressed, stream_resident, stream_buffers, readers, bank)."));
}

bool WaveGraph::set_load_policy(const Dictionary &p_policy) {
	ERR_FAIL_COND_V(!wgb::runtime_loaded(), false);
	return wgb::runtime_call("set_load_policy", args(p_policy));
}

void WaveGraph::set_audit_force_allocation(bool p_enabled) {
	if (wgb::runtime_loaded()) {
		wgapi.wg_audit_force_allocation(p_enabled ? 1 : 0);
	}
	wgb::set_bridge_force_allocation(p_enabled);
}

Ref<AudioStreamPlayback> WaveGraph::_instantiate_playback() const {
	live_link::ensure_registered();
	if (live_link::recording()) {
		live_link::record(get_path(), "play", String(), Variant());
	}
	Ref<WaveGraphPlayback> playback;
	playback.instantiate();
	playback->stream = Ref<WaveGraph>(const_cast<WaveGraph *>(this));
	if (handle) {
		_sync();
		playback->voice = wgapi.wg_voice_create(handle);
		if (live_flag::rolling() && playback->voice) {
			live_flag::player_created(get_path(), wgapi.wg_voice_trace_id(playback->voice));
		}
	}
	return playback;
}

String WaveGraph::_get_stream_name() const {
	return get_path().is_empty() ? String("WaveGraph") : get_path().get_file();
}

double WaveGraph::_get_length() const {
	return 0.0;
}

bool WaveGraph::_is_monophonic() const {
	return false;
}

TypedArray<Dictionary> WaveGraph::_get_parameter_list() const {
	TypedArray<Dictionary> list;
	if (!handle) {
		return list;
	}
	const Array params = call_runtime("get_parameter_list");
	for (int64_t i = 0; i < params.size(); i++) {
		const Dictionary p = params[i];
		const String type = p["type"];
		const bool hidden = p["hidden"];
		Dictionary d;
		d["name"] = p["name"];
		// World data (Spatial Info, Caption nodes): set by the emitters, never
		// shown in the inspector or saved with scenes.
		d["usage"] = hidden ? PROPERTY_USAGE_NONE : PROPERTY_USAGE_DEFAULT;
		if (hidden) {
			d["type"] = type == "enum" ? Variant::INT : Variant::FLOAT;
			d["hint"] = PROPERTY_HINT_NONE;
			d["hint_string"] = "";
			d["default_value"] = type == "enum" ? Variant(int64_t(double(p["default"]))) : Variant(double(p["default"]));
		} else if (type == "enum") {
			d["type"] = Variant::INT;
			d["hint"] = PROPERTY_HINT_ENUM;
			d["hint_string"] = String(",").join(PackedStringArray(p["options"]));
			d["default_value"] = int64_t(double(p["default"]));
		} else if (type == "bool") {
			d["type"] = Variant::BOOL;
			d["hint"] = PROPERTY_HINT_NONE;
			d["hint_string"] = "";
			d["default_value"] = double(p["default"]) != 0.0;
		} else {
			d["type"] = Variant::FLOAT;
			d["hint"] = PROPERTY_HINT_RANGE;
			d["hint_string"] = String::num(double(p["min"])) + String(",") + String::num(double(p["max"])) + String(",0.001");
			d["default_value"] = double(p["default"]);
		}
		list.push_back(d);
	}
	return list;
}

void WaveGraph::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add_node", "type", "position"), &WaveGraph::add_node);
	ClassDB::bind_method(D_METHOD("remove_node", "id"), &WaveGraph::remove_node);
	ClassDB::bind_method(D_METHOD("has_node", "id"), &WaveGraph::has_node);
	ClassDB::bind_method(D_METHOD("get_node_ids"), &WaveGraph::get_node_ids);
	ClassDB::bind_method(D_METHOD("get_node", "id"), &WaveGraph::get_node);
	ClassDB::bind_method(D_METHOD("set_node_position", "id", "position"), &WaveGraph::set_node_position);
	ClassDB::bind_method(D_METHOD("set_node_property", "id", "key", "value"), &WaveGraph::set_node_property);
	ClassDB::bind_method(D_METHOD("get_node_property", "id", "key"), &WaveGraph::get_node_property);
	ClassDB::bind_method(D_METHOD("restore_node", "node"), &WaveGraph::restore_node);
	ClassDB::bind_method(D_METHOD("connect_pins", "from", "from_pin", "to", "to_pin"), &WaveGraph::connect_pins);
	ClassDB::bind_method(D_METHOD("disconnect_pins", "from", "from_pin", "to", "to_pin"), &WaveGraph::disconnect_pins);
	ClassDB::bind_method(D_METHOD("can_connect", "from", "from_pin", "to", "to_pin"), &WaveGraph::can_connect);
	ClassDB::bind_method(D_METHOD("get_connections"), &WaveGraph::get_connections);
	ClassDB::bind_method(D_METHOD("add_input", "name", "type", "mode"), &WaveGraph::add_input, DEFVAL("float"), DEFVAL("continuous"));
	ClassDB::bind_method(D_METHOD("remove_input", "name"), &WaveGraph::remove_input);
	ClassDB::bind_method(D_METHOD("rename_input", "old_name", "new_name"), &WaveGraph::rename_input);
	ClassDB::bind_method(D_METHOD("set_input_property", "name", "key", "value"), &WaveGraph::set_input_property);
	ClassDB::bind_method(D_METHOD("get_inputs"), &WaveGraph::get_inputs);
	ClassDB::bind_method(D_METHOD("compile"), &WaveGraph::compile);
	ClassDB::bind_method(D_METHOD("get_diagnostics"), &WaveGraph::get_diagnostics);
	ClassDB::bind_method(D_METHOD("is_playable"), &WaveGraph::is_playable);
	ClassDB::bind_method(D_METHOD("get_revision"), &WaveGraph::get_revision);
	ClassDB::bind_method(D_METHOD("get_clip_paths"), &WaveGraph::get_clip_paths);
	ClassDB::bind_method(D_METHOD("get_node_pins", "id"), &WaveGraph::get_node_pins);
	ClassDB::bind_method(D_METHOD("make_subgraph", "ids", "path"), &WaveGraph::make_subgraph);
	ClassDB::bind_method(D_METHOD("rename_subgraph_pin", "node", "old_name", "new_name"), &WaveGraph::rename_subgraph_pin);
	ClassDB::bind_method(D_METHOD("update_subgraph_pin_references", "path", "old_name", "new_name"), &WaveGraph::update_subgraph_pin_references);
	ClassDB::bind_method(D_METHOD("to_text"), &WaveGraph::to_text);
	ClassDB::bind_method(D_METHOD("from_text", "text"), &WaveGraph::from_text);
	ClassDB::bind_method(D_METHOD("set_random_seed", "seed"), &WaveGraph::set_random_seed);
	ClassDB::bind_method(D_METHOD("get_random_seed"), &WaveGraph::get_random_seed);
	ClassDB::bind_method(D_METHOD("reset_random"), &WaveGraph::reset_random);
	ClassDB::bind_method(D_METHOD("set_block_size", "frames"), &WaveGraph::set_block_size);
	ClassDB::bind_method(D_METHOD("get_block_size"), &WaveGraph::get_block_size);
	ClassDB::bind_method(D_METHOD("get_voice_trace"), &WaveGraph::get_voice_trace);
	ClassDB::bind_method(D_METHOD("set_inspect", "enabled"), &WaveGraph::set_inspect);
	ClassDB::bind_method(D_METHOD("get_inspect"), &WaveGraph::get_inspect);
	ClassDB::bind_method(D_METHOD("get_wire_activity"), &WaveGraph::get_wire_activity);
	ClassDB::bind_method(D_METHOD("get_pin_values"), &WaveGraph::get_pin_values);
	ClassDB::bind_method(D_METHOD("fire", "input"), &WaveGraph::fire);
	ClassDB::bind_method(D_METHOD("get_scope", "frames"), &WaveGraph::get_scope);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_clip_peaks", "path", "buckets"), &WaveGraph::get_clip_peaks);
	ClassDB::bind_method(D_METHOD("render_voice", "inputs", "max_frames", "changes", "seed"), &WaveGraph::render_voice, DEFVAL(Array()), DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("bounce", "path", "inputs", "seconds", "changes", "seed", "bits"), &WaveGraph::bounce, DEFVAL(Array()), DEFVAL(-1), DEFVAL(16));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("encode_wav", "frames", "mix_rate", "bits"), &WaveGraph::encode_wav);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("frames_to_stream", "frames"), &WaveGraph::frames_to_stream);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_frame_peaks", "frames", "buckets"), &WaveGraph::get_frame_peaks);
	ClassDB::bind_method(D_METHOD("get_node_costs"), &WaveGraph::get_node_costs);
	ClassDB::bind_method(D_METHOD("reset_node_costs"), &WaveGraph::reset_node_costs);
	ClassDB::bind_method(D_METHOD("set_extra", "key", "value"), &WaveGraph::set_extra);
	ClassDB::bind_method(D_METHOD("get_extra", "key", "default"), &WaveGraph::get_extra, DEFVAL(Variant()));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("apply_live_update", "path", "text"), &WaveGraph::apply_live_update);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("live_message", "message", "data"), &WaveGraph::live_message);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("live_record_start", "max_events"), &WaveGraph::live_record_start, DEFVAL(8192));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("live_record_stop"), &WaveGraph::live_record_stop);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("live_is_recording"), &WaveGraph::live_is_recording);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("flag_moment", "note"), &WaveGraph::flag_moment, DEFVAL(String()));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("render_capture", "capture", "options"), &WaveGraph::render_capture, DEFVAL(Dictionary()));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_live_link_port"), &WaveGraph::get_live_link_port);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("live_link_listen", "port", "lan"), &WaveGraph::live_link_listen, DEFVAL(false));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("set_live_link_pairing_code", "code"), &WaveGraph::set_live_link_pairing_code);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_live_link_pairing_code"), &WaveGraph::get_live_link_pairing_code);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("live_request", "request"), &WaveGraph::live_request);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_clip_length", "path"), &WaveGraph::get_clip_length);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("clear_clip_cache"), &WaveGraph::clear_clip_cache);
	ClassDB::bind_method(D_METHOD("_get_clip_cache_size"), &WaveGraph::_get_clip_cache_size);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("_sdk_test_pack", "action"), &WaveGraph::_sdk_test_pack);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("find_zero_crossing", "path", "seconds", "direction"), &WaveGraph::find_zero_crossing, DEFVAL(0));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("euclidean_pattern", "pulses", "steps", "rotation"), &WaveGraph::euclidean_pattern, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("clear_voice_trace"), &WaveGraph::clear_voice_trace);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_node_catalog"), &WaveGraph::get_node_catalog);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_mix_stats"), &WaveGraph::get_mix_stats);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_node_packs"), &WaveGraph::get_node_packs);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("reset_mix_stats"), &WaveGraph::reset_mix_stats);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("load_bank", "path"), &WaveGraph::load_bank);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_bank_info", "path"), &WaveGraph::get_bank_info);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_loaded_banks"), &WaveGraph::get_loaded_banks);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("find_bank_graph", "name"), &WaveGraph::find_bank_graph);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("load_bank_manifest", "path", "verify"), &WaveGraph::load_bank_manifest, DEFVAL(true));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("post_dialogue", "id", "node"), &WaveGraph::post_dialogue, DEFVAL(Variant()));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_memory_stats"), &WaveGraph::get_memory_stats);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("set_state", "group", "state"), &WaveGraph::set_state);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_state", "group"), &WaveGraph::get_state);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("set_global_parameter", "name", "value"), &WaveGraph::set_global_parameter);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_global_parameter", "name"), &WaveGraph::get_global_parameter);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("reset_memory_stats"), &WaveGraph::reset_memory_stats);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("set_memory_budget", "category", "bytes"), &WaveGraph::set_memory_budget);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("set_load_policy", "policy"), &WaveGraph::set_load_policy);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("set_audit_force_allocation", "enabled"), &WaveGraph::set_audit_force_allocation);

	ClassDB::bind_method(D_METHOD("set_category", "category"), &WaveGraph::set_category);
	ClassDB::bind_method(D_METHOD("get_category"), &WaveGraph::get_category);
	ClassDB::bind_method(D_METHOD("set_priority", "priority"), &WaveGraph::set_priority);
	ClassDB::bind_method(D_METHOD("get_priority"), &WaveGraph::get_priority);
	ClassDB::bind_method(D_METHOD("set_virtualize", "enabled"), &WaveGraph::set_virtualize);
	ClassDB::bind_method(D_METHOD("get_virtualize"), &WaveGraph::get_virtualize);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("measure_loudness", "path"), &WaveGraph::measure_loudness);

	_bind_reuse_methods(); // wave_graph_reuse.cpp
	ClassDB::bind_method(D_METHOD("set_document", "text"), &WaveGraph::set_document);
	ClassDB::bind_method(D_METHOD("get_document"), &WaveGraph::get_document);
	// First, so the explicit properties below (also in the document) agree with it.
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "document", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_document", "get_document");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "random_seed"), "set_random_seed", "get_random_seed");
	ADD_GROUP("Mixing", "");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "category"), "set_category", "get_category");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "priority"), "set_priority", "get_priority");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "virtualize"), "set_virtualize", "get_virtualize");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "block_size", PROPERTY_HINT_RANGE, "16,256,1", PROPERTY_USAGE_NONE), "set_block_size", "get_block_size");

	ADD_SIGNAL(MethodInfo("graph_changed"));
}

// ---------------------------------------------------------------------------
// .wavegraph files (text stays text)

PackedStringArray ResourceFormatLoaderWaveGraph::_get_recognized_extensions() const {
	PackedStringArray e;
	e.push_back("wavegraph");
	return e;
}

bool ResourceFormatLoaderWaveGraph::_handles_type(const StringName &p_type) const {
	return p_type == StringName("WaveGraph") || p_type == StringName("AudioStream") || p_type == StringName("Resource");
}

String ResourceFormatLoaderWaveGraph::_get_resource_type(const String &p_path) const {
	return p_path.get_extension().to_lower() == "wavegraph" ? "WaveGraph" : "";
}

PackedStringArray ResourceFormatLoaderWaveGraph::_get_dependencies(const String &p_path, bool p_add_types) const {
	PackedStringArray deps;
	Ref<WaveGraph> g;
	g.instantiate();
	if (g->from_text(FileAccess::get_file_as_string(p_path)) != OK) {
		return deps;
	}
	const PackedStringArray paths = g->get_clip_paths();
	for (const String &p : paths) {
		// Only Godot resources: a sample referenced in place (an absolute path) isn't
		// one; the export plugin packs it instead.
		if (!p.begins_with("res://") && !p.begins_with("uid://")) {
			continue;
		}
		deps.push_back(p_add_types ? p + String("::AudioStream") : p);
	}
	return deps;
}

Error ResourceFormatLoaderWaveGraph::_rename_dependencies(const String &p_path, const Dictionary &p_renames) const {
	Ref<WaveGraph> g;
	g.instantiate();
	Error err = g->from_text(FileAccess::get_file_as_string(p_path));
	if (err != OK) {
		return err;
	}
	for (const int32_t id : g->get_node_ids()) {
		const Dictionary props = g->get_node(id)["properties"];
		const Variant renamed = map_strings(props, [&](const String &s) {
			return p_renames.has(s) ? String(p_renames[s]) : s;
		});
		const Dictionary r = renamed;
		const Array keys = r.keys();
		for (int64_t k = 0; k < keys.size(); k++) {
			g->set_node_property(id, keys[k], r[keys[k]]);
		}
	}
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::WRITE);
	if (f.is_null()) {
		return ERR_CANT_OPEN;
	}
	f->store_string(g->to_text());
	return OK;
}

Variant ResourceFormatLoaderWaveGraph::_load(const String &p_path, const String &p_original_path, bool p_use_sub_threads, int32_t p_cache_mode) const {
	if (!FileAccess::file_exists(p_path)) {
		return ERR_FILE_NOT_FOUND;
	}
	live_link::ensure_registered();
	Ref<WaveGraph> g;
	g.instantiate();
	// A Live Link patch sent before the game loaded this graph wins over the file.
	const String key = p_original_path.is_empty() ? p_path : p_original_path;
	String text;
	if (!live_link::patched_text(key, text)) {
		text = FileAccess::get_file_as_string(p_path);
	}
	const Error err = g->from_text(text);
	if (err != OK) {
		return err;
	}
	live_link::note_loaded(key);
	return g;
}

Error ResourceFormatSaverWaveGraph::_save(const Ref<Resource> &p_resource, const String &p_path, uint32_t p_flags) {
	Ref<WaveGraph> g = p_resource;
	if (g.is_null()) {
		return ERR_INVALID_PARAMETER;
	}
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::WRITE);
	if (f.is_null()) {
		return ERR_CANT_OPEN;
	}
	f->store_string(g->to_text());
	return OK;
}

bool ResourceFormatSaverWaveGraph::_recognize(const Ref<Resource> &p_resource) const {
	return Object::cast_to<WaveGraph>(p_resource.ptr()) != nullptr;
}

PackedStringArray ResourceFormatSaverWaveGraph::_get_recognized_extensions(const Ref<Resource> &p_resource) const {
	PackedStringArray e;
	if (Object::cast_to<WaveGraph>(p_resource.ptr())) {
		e.push_back("wavegraph");
	}
	return e;
}
