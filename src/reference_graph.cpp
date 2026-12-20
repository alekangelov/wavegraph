// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — WaveGraphReference, forwarded to the runtime.

#include "reference_graph.h"

#include "audit.h"
#include "host.h"
#include "wave_graph.h"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <vector>

using namespace godot;
using wgb::args;

namespace {

const char *SURFACE_NAMES = "Gravel,Concrete";

String clip_hint() {
	return String::num_int64(Variant::OBJECT) + String("/") + String::num_int64(PROPERTY_HINT_RESOURCE_TYPE) + String(":AudioStream");
}

} // namespace

// ---------------------------------------------------------------------------
// Playback

WaveGraphReferencePlayback::~WaveGraphReferencePlayback() {
	if (voice) {
		wgapi.wg_reference_voice_destroy(voice);
		voice = nullptr;
	}
}

void WaveGraphReferencePlayback::_start(double p_from_pos) {
	if (voice) {
		wgapi.wg_reference_voice_start(voice);
	}
}

void WaveGraphReferencePlayback::_stop() {
	if (voice) {
		wgapi.wg_reference_voice_stop(voice);
	}
}

bool WaveGraphReferencePlayback::_is_playing() const {
	return voice && wgapi.wg_reference_voice_is_playing(voice);
}

int32_t WaveGraphReferencePlayback::_get_loop_count() const {
	return 0;
}

double WaveGraphReferencePlayback::_get_playback_position() const {
	return voice ? wgapi.wg_reference_voice_position(voice) : 0.0;
}

void WaveGraphReferencePlayback::_seek(double p_position) {
}

int32_t WaveGraphReferencePlayback::_mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) {
	wgb::AuditScope audit;
	if (!voice) {
		return 0;
	}
	return wgapi.wg_reference_voice_mix(voice, reinterpret_cast<float *>(p_buffer), p_frames, p_rate_scale);
}

void WaveGraphReferencePlayback::_set_parameter(const StringName &p_name, const Variant &p_value) {
	if (!voice) {
		return;
	}
	const CharString name = String(p_name).utf8();
	// "surface" is an enum (an int), "speed" a float.
	const double v = String(p_name) == "surface" ? double(int64_t(p_value)) : double(float(p_value));
	wgapi.wg_reference_voice_set_input(voice, name.get_data(), v);
}

Variant WaveGraphReferencePlayback::_get_parameter(const StringName &p_name) const {
	if (!voice) {
		return Variant();
	}
	const CharString name = String(p_name).utf8();
	const double v = wgapi.wg_reference_voice_get_input(voice, name.get_data());
	if (String(p_name) == "surface") {
		return int64_t(v);
	}
	if (String(p_name) == "speed") {
		return float(v);
	}
	return Variant();
}

// ---------------------------------------------------------------------------
// WaveGraphReference

WaveGraphReference::WaveGraphReference() {
	if (wgb::runtime_loaded()) {
		handle = wgapi.wg_reference_create(wgb::rt());
	}
}

WaveGraphReference::~WaveGraphReference() {
	if (handle) {
		wgapi.wg_reference_release(handle);
		handle = nullptr;
	}
}

Variant WaveGraphReference::_call(const char *p_method, const Array &p_args) const {
	ERR_FAIL_NULL_V_MSG(handle, Variant(), "WaveGraph: the runtime isn't loaded.");
	wgb::Text out;
	const std::string a = wgb::encode(p_args);
	const int32_t err = wgapi.wg_reference_call(handle, p_method, a.c_str(), out.get());
	ERR_FAIL_COND_V_MSG(err != WG_OK, Variant(), String("WaveGraph runtime: ") + p_method + String(" failed."));
	return wgb::decode(out.c_str());
}

// Decodes every clip with Godot's own playback and hands the runtime the PCM.
void WaveGraphReference::_ensure_prepared() const {
	if (!handle) {
		return;
	}
	wgb::sync_mix_rate();
	const double rate = AudioServer::get_singleton()->get_mix_rate();
	if (!prepared_dirty && rate == prepared_rate) {
		return;
	}
	for (int s = 0; s < SURFACE_COUNT; s++) {
		std::vector<wg_clip *> clips;
		Array errors;
		for (int64_t i = 0; i < surface_clips[s].size(); i++) {
			String error;
			wg_clip *clip = wgb::prepare_clip(surface_clips[s][i], rate, error);
			if (!clip) {
				const String message = String("WaveGraphReference surface ") + String::num_int64(s) + String(" clip ") + String::num_int64(i) + String(": ") + error;
				errors.push_back(message);
				UtilityFunctions::push_error(message);
			}
			clips.push_back(clip);
		}
		const std::string errors_json = wgb::encode(errors);
		wgapi.wg_reference_set_clips(handle, s, clips.data(), int32_t(clips.size()), nullptr, 0, errors_json.c_str());
		for (wg_clip *c : clips) {
			if (c) {
				wgapi.wg_clip_release(c);
			}
		}
	}
	prepared_rate = rate;
	prepared_dirty = false;
}

void WaveGraphReference::set_length_seconds(double p_seconds) {
	_call("set_length_seconds", args(p_seconds));
	emit_changed();
}

double WaveGraphReference::get_length_seconds() const {
	return _call("get_length_seconds");
}

void WaveGraphReference::set_speed_smoothing_ms(double p_ms) {
	_call("set_speed_smoothing_ms", args(p_ms));
	emit_changed();
}

double WaveGraphReference::get_speed_smoothing_ms() const {
	return _call("get_speed_smoothing_ms");
}

void WaveGraphReference::set_surface_0_clips(const TypedArray<AudioStream> &p_clips) {
	surface_clips[0] = p_clips;
	prepared_dirty = true;
	emit_changed();
}

TypedArray<AudioStream> WaveGraphReference::get_surface_0_clips() const {
	return surface_clips[0];
}

void WaveGraphReference::set_surface_1_clips(const TypedArray<AudioStream> &p_clips) {
	surface_clips[1] = p_clips;
	prepared_dirty = true;
	emit_changed();
}

TypedArray<AudioStream> WaveGraphReference::get_surface_1_clips() const {
	return surface_clips[1];
}

void WaveGraphReference::set_surface_0_weights(const PackedFloat32Array &p_weights) {
	surface_weights[0] = p_weights;
	_call("set_surface_weights", args(0, p_weights));
	emit_changed();
}

PackedFloat32Array WaveGraphReference::get_surface_0_weights() const {
	return surface_weights[0];
}

void WaveGraphReference::set_surface_1_weights(const PackedFloat32Array &p_weights) {
	surface_weights[1] = p_weights;
	_call("set_surface_weights", args(1, p_weights));
	emit_changed();
}

PackedFloat32Array WaveGraphReference::get_surface_1_weights() const {
	return surface_weights[1];
}

void WaveGraphReference::set_no_repeat(int32_t p_count) {
	_call("set_no_repeat", args(p_count));
	emit_changed();
}

int32_t WaveGraphReference::get_no_repeat() const {
	return _call("get_no_repeat");
}

void WaveGraphReference::set_pitch_variation(double p_semitones) {
	_call("set_pitch_variation", args(p_semitones));
	emit_changed();
}

double WaveGraphReference::get_pitch_variation() const {
	return _call("get_pitch_variation");
}

void WaveGraphReference::set_random_seed(int64_t p_seed) {
	_call("set_random_seed", args(p_seed));
	emit_changed();
}

int64_t WaveGraphReference::get_random_seed() const {
	return _call("get_random_seed");
}

void WaveGraphReference::set_start_delay_ms(double p_ms) {
	_call("set_start_delay_ms", args(p_ms));
	emit_changed();
}

double WaveGraphReference::get_start_delay_ms() const {
	return _call("get_start_delay_ms");
}

void WaveGraphReference::set_delay_ms(double p_ms) {
	_call("set_delay_ms", args(p_ms));
	emit_changed();
}

double WaveGraphReference::get_delay_ms() const {
	return _call("get_delay_ms");
}

void WaveGraphReference::set_delay_mix(double p_mix) {
	_call("set_delay_mix", args(p_mix));
	emit_changed();
}

double WaveGraphReference::get_delay_mix() const {
	return _call("get_delay_mix");
}

void WaveGraphReference::reset_random() {
	_call("reset_random");
}

PackedInt32Array WaveGraphReference::simulate_picks(int p_surface, int p_count) const {
	_ensure_prepared();
	return _call("simulate_picks", args(p_surface, p_count));
}

bool WaveGraphReference::prepare() {
	prepared_dirty = true;
	_ensure_prepared();
	return get_prepare_errors().is_empty();
}

PackedStringArray WaveGraphReference::get_prepare_errors() const {
	return _call("get_prepare_errors");
}

int64_t WaveGraphReference::get_prepared_frames(int p_surface, int p_index) const {
	_ensure_prepared();
	return _call("get_prepared_frames", args(p_surface, p_index));
}

int64_t WaveGraphReference::get_frames_mixed() const {
	return _call("get_frames_mixed");
}

Array WaveGraphReference::get_voice_trace() const {
	return _call("get_voice_trace");
}

void WaveGraphReference::clear_voice_trace() {
	_call("clear_voice_trace");
}

Dictionary WaveGraphReference::get_mix_stats() {
	return WaveGraph::get_mix_stats();
}

void WaveGraphReference::reset_mix_stats() {
	WaveGraph::reset_mix_stats();
}

void WaveGraphReference::set_audit_force_allocation(bool p_enabled) {
	WaveGraph::set_audit_force_allocation(p_enabled);
}

PackedVector2Array WaveGraphReference::render_voice(const Dictionary &p_inputs, int64_t p_max_frames, const Array &p_changes) {
	PackedVector2Array out;
	if (!handle || p_max_frames <= 0) {
		return out;
	}
	_ensure_prepared();
	out.resize(p_max_frames);
	const std::string inputs = wgb::encode(p_inputs);
	const std::string changes = wgb::encode(p_changes);
	const int64_t n = wgapi.wg_reference_render(handle, inputs.c_str(), changes.c_str(), p_max_frames, reinterpret_cast<float *>(out.ptrw()));
	out.resize(n);
	return out;
}

Ref<AudioStreamPlayback> WaveGraphReference::_instantiate_playback() const {
	_ensure_prepared();
	Ref<WaveGraphReferencePlayback> playback;
	playback.instantiate();
	playback->stream = Ref<WaveGraphReference>(const_cast<WaveGraphReference *>(this));
	if (handle) {
		playback->voice = wgapi.wg_reference_voice_create(handle);
	}
	return playback;
}

String WaveGraphReference::_get_stream_name() const {
	return "WaveGraphReference";
}

double WaveGraphReference::_get_length() const {
	return 0.0; // varies per voice
}

bool WaveGraphReference::_is_monophonic() const {
	return false;
}

TypedArray<Dictionary> WaveGraphReference::_get_parameter_list() const {
	TypedArray<Dictionary> list;
	Dictionary surface;
	surface["name"] = "surface";
	surface["type"] = Variant::INT;
	surface["hint"] = PROPERTY_HINT_ENUM;
	surface["hint_string"] = SURFACE_NAMES;
	surface["usage"] = PROPERTY_USAGE_DEFAULT;
	surface["default_value"] = 0;
	list.push_back(surface);
	Dictionary speed;
	speed["name"] = "speed";
	speed["type"] = Variant::FLOAT;
	speed["hint"] = PROPERTY_HINT_RANGE;
	speed["hint_string"] = "0,1,0.01";
	speed["usage"] = PROPERTY_USAGE_DEFAULT;
	speed["default_value"] = 1.0;
	list.push_back(speed);
	return list;
}

void WaveGraphReference::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_length_seconds", "seconds"), &WaveGraphReference::set_length_seconds);
	ClassDB::bind_method(D_METHOD("get_length_seconds"), &WaveGraphReference::get_length_seconds);
	ClassDB::bind_method(D_METHOD("set_speed_smoothing_ms", "ms"), &WaveGraphReference::set_speed_smoothing_ms);
	ClassDB::bind_method(D_METHOD("get_speed_smoothing_ms"), &WaveGraphReference::get_speed_smoothing_ms);
	ClassDB::bind_method(D_METHOD("set_surface_0_clips", "clips"), &WaveGraphReference::set_surface_0_clips);
	ClassDB::bind_method(D_METHOD("get_surface_0_clips"), &WaveGraphReference::get_surface_0_clips);
	ClassDB::bind_method(D_METHOD("set_surface_1_clips", "clips"), &WaveGraphReference::set_surface_1_clips);
	ClassDB::bind_method(D_METHOD("get_surface_1_clips"), &WaveGraphReference::get_surface_1_clips);
	ClassDB::bind_method(D_METHOD("set_surface_0_weights", "weights"), &WaveGraphReference::set_surface_0_weights);
	ClassDB::bind_method(D_METHOD("get_surface_0_weights"), &WaveGraphReference::get_surface_0_weights);
	ClassDB::bind_method(D_METHOD("set_surface_1_weights", "weights"), &WaveGraphReference::set_surface_1_weights);
	ClassDB::bind_method(D_METHOD("get_surface_1_weights"), &WaveGraphReference::get_surface_1_weights);
	ClassDB::bind_method(D_METHOD("set_no_repeat", "count"), &WaveGraphReference::set_no_repeat);
	ClassDB::bind_method(D_METHOD("get_no_repeat"), &WaveGraphReference::get_no_repeat);
	ClassDB::bind_method(D_METHOD("set_pitch_variation", "semitones"), &WaveGraphReference::set_pitch_variation);
	ClassDB::bind_method(D_METHOD("get_pitch_variation"), &WaveGraphReference::get_pitch_variation);
	ClassDB::bind_method(D_METHOD("set_random_seed", "seed"), &WaveGraphReference::set_random_seed);
	ClassDB::bind_method(D_METHOD("get_random_seed"), &WaveGraphReference::get_random_seed);
	ClassDB::bind_method(D_METHOD("set_start_delay_ms", "ms"), &WaveGraphReference::set_start_delay_ms);
	ClassDB::bind_method(D_METHOD("get_start_delay_ms"), &WaveGraphReference::get_start_delay_ms);
	ClassDB::bind_method(D_METHOD("set_delay_ms", "ms"), &WaveGraphReference::set_delay_ms);
	ClassDB::bind_method(D_METHOD("get_delay_ms"), &WaveGraphReference::get_delay_ms);
	ClassDB::bind_method(D_METHOD("set_delay_mix", "mix"), &WaveGraphReference::set_delay_mix);
	ClassDB::bind_method(D_METHOD("get_delay_mix"), &WaveGraphReference::get_delay_mix);
	ClassDB::bind_method(D_METHOD("reset_random"), &WaveGraphReference::reset_random);
	ClassDB::bind_method(D_METHOD("simulate_picks", "surface", "count"), &WaveGraphReference::simulate_picks);
	ClassDB::bind_method(D_METHOD("prepare"), &WaveGraphReference::prepare);
	ClassDB::bind_method(D_METHOD("get_prepare_errors"), &WaveGraphReference::get_prepare_errors);
	ClassDB::bind_method(D_METHOD("get_prepared_frames", "surface", "index"), &WaveGraphReference::get_prepared_frames);
	ClassDB::bind_method(D_METHOD("get_frames_mixed"), &WaveGraphReference::get_frames_mixed);
	ClassDB::bind_method(D_METHOD("get_voice_trace"), &WaveGraphReference::get_voice_trace);
	ClassDB::bind_method(D_METHOD("render_voice", "inputs", "max_frames", "changes"), &WaveGraphReference::render_voice, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("clear_voice_trace"), &WaveGraphReference::clear_voice_trace);
	ClassDB::bind_static_method("WaveGraphReference", D_METHOD("get_mix_stats"), &WaveGraphReference::get_mix_stats);
	ClassDB::bind_static_method("WaveGraphReference", D_METHOD("reset_mix_stats"), &WaveGraphReference::reset_mix_stats);
	ClassDB::bind_static_method("WaveGraphReference", D_METHOD("set_audit_force_allocation", "enabled"), &WaveGraphReference::set_audit_force_allocation);

	ADD_GROUP("Clips", "");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "surface_0_clips", PROPERTY_HINT_TYPE_STRING, clip_hint()), "set_surface_0_clips", "get_surface_0_clips");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "surface_1_clips", PROPERTY_HINT_TYPE_STRING, clip_hint()), "set_surface_1_clips", "get_surface_1_clips");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_FLOAT32_ARRAY, "surface_0_weights"), "set_surface_0_weights", "get_surface_0_weights");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_FLOAT32_ARRAY, "surface_1_weights"), "set_surface_1_weights", "get_surface_1_weights");
	ADD_GROUP("Variation", "");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "no_repeat", PROPERTY_HINT_RANGE, "0,16,1"), "set_no_repeat", "get_no_repeat");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "pitch_variation", PROPERTY_HINT_RANGE, "0,12,0.1,suffix:st"), "set_pitch_variation", "get_pitch_variation");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "random_seed"), "set_random_seed", "get_random_seed");
	ADD_GROUP("Timing", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "start_delay_ms", PROPERTY_HINT_RANGE, "0,2000,1,suffix:ms"), "set_start_delay_ms", "get_start_delay_ms");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "delay_ms", PROPERTY_HINT_RANGE, "0,1000,1,suffix:ms"), "set_delay_ms", "get_delay_ms");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "delay_mix", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_delay_mix", "get_delay_mix");
	ADD_GROUP("Playback", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "speed_smoothing_ms", PROPERTY_HINT_RANGE, "0,200,1,suffix:ms"), "set_speed_smoothing_ms", "get_speed_smoothing_ms");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "length_seconds", PROPERTY_HINT_RANGE, "0.01,60,0.01,suffix:s"), "set_length_seconds", "get_length_seconds");
}
