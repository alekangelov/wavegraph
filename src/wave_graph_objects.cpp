// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — object audio, binaural and ambisonics (see
// wave_graph_objects.h).

#include "wave_graph_objects.h"

#include "audit.h"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace godot;

namespace {

Dictionary parse_json(const wgb::Text &p_text) {
	const Variant v = JSON::parse_string(p_text.string());
	return v.get_type() == Variant::DICTIONARY ? Dictionary(v) : Dictionary();
}

void set_input(wg_voice *p_voice, const StringName &p_name, const Variant &p_value) {
	if (!p_voice || !wgapi.wg_voice_is_valid(p_voice)) {
		return;
	}
	const CharString name = String(p_name).utf8();
	const int32_t i = wgapi.wg_voice_find_input(p_voice, name.get_data());
	if (i < 0) {
		return;
	}
	const int32_t type = wgapi.wg_voice_input_type(p_voice, i);
	const double v = (p_value.get_type() == Variant::BOOL || type == WG_INPUT_TRIGGER || type == WG_INPUT_BOOL) ? (bool(p_value) ? 1.0 : 0.0) : double(p_value);
	wgapi.wg_voice_set_input(p_voice, i, v);
}

// Azimuth (+ right), elevation (+ up) and distance of p_source for a
// listener (Godot: -z forward, y up).
void direction_of(const Transform3D &p_listener, const Vector3 &p_source, float &r_az, float &r_el, float &r_dist) {
	const Vector3 v = p_listener.basis.xform_inv(p_source - p_listener.origin);
	r_dist = float(v.length());
	const double horiz = std::sqrt(double(v.x) * v.x + double(v.z) * v.z);
	r_az = float(std::atan2(double(v.x), -double(v.z)) * 180.0 / 3.14159265358979323846);
	r_el = float(std::atan2(double(v.y), horiz) * 180.0 / 3.14159265358979323846);
}

// A small WAV reader (PCM 16/24/32, float 32; WAVE_FORMAT_EXTENSIBLE) for
// AmbiX files inside the project (also in an exported .pck).
bool read_wav(const PackedByteArray &p_bytes, std::vector<float> &r_samples, int32_t &r_channels, double &r_rate, String &r_error) {
	const uint8_t *d = p_bytes.ptr();
	const int64_t n = p_bytes.size();
	auto u16 = [&](int64_t at) { return uint32_t(d[at]) | (uint32_t(d[at + 1]) << 8); };
	auto u32 = [&](int64_t at) { return u16(at) | (u16(at + 2) << 16); };
	if (n < 12 || std::memcmp(d, "RIFF", 4) != 0 || std::memcmp(d + 8, "WAVE", 4) != 0) {
		r_error = "not a WAV file";
		return false;
	}
	int64_t at = 12;
	int32_t format = 0, bits = 0;
	r_channels = 0;
	while (at + 8 <= n) {
		const uint32_t size = u32(at + 4);
		const int64_t body = at + 8;
		if (body + int64_t(size) > n) {
			break;
		}
		if (std::memcmp(d + at, "fmt ", 4) == 0 && size >= 16) {
			format = int32_t(u16(body));
			r_channels = int32_t(u16(body + 2));
			r_rate = double(u32(body + 4));
			bits = int32_t(u16(body + 14));
			if (format == 0xFFFE && size >= 26) {
				format = int32_t(u16(body + 24)); // the sub-format's first two bytes
			}
		} else if (std::memcmp(d + at, "data", 4) == 0) {
			if (r_channels <= 0 || bits == 0) {
				r_error = "the WAV file has no format before its data";
				return false;
			}
			const int32_t bytes = bits / 8;
			const int64_t count = int64_t(size) / bytes;
			r_samples.resize(size_t(count));
			for (int64_t i = 0; i < count; i++) {
				const uint8_t *s = d + body + i * bytes;
				float v = 0.0f;
				if (format == 3 && bits == 32) {
					std::memcpy(&v, s, 4);
				} else if (format == 1 && bits == 16) {
					v = float(int16_t(u16(s - d))) / 32768.0f;
				} else if (format == 1 && bits == 24) {
					const int32_t x = int32_t((uint32_t(s[0]) << 8) | (uint32_t(s[1]) << 16) | (uint32_t(s[2]) << 24)) >> 8;
					v = float(x) / 8388608.0f;
				} else if (format == 1 && bits == 32) {
					int32_t x;
					std::memcpy(&x, s, 4);
					v = float(double(x) / 2147483648.0);
				} else {
					r_error = "unsupported WAV sample format";
					return false;
				}
				r_samples[size_t(i)] = v;
			}
			return true;
		}
		at = body + size + (size & 1);
	}
	r_error = "the WAV file has no data";
	return false;
}

} // namespace

// ---------------------------------------------------------------------------
// WaveGraphBinaural

WaveGraphBinauralPlayback::~WaveGraphBinauralPlayback() {
	if (voice) {
		wgapi.wg_voice_destroy(voice);
	}
	if (binaural) {
		wgapi.wg_binaural_destroy(binaural);
	}
}

void WaveGraphBinauralPlayback::_start(double p_from_pos) {
	if (voice) {
		wgapi.wg_binaural_reset(binaural);
		wgapi.wg_voice_start(voice);
	}
}

void WaveGraphBinauralPlayback::_stop() {
	if (voice) {
		wgapi.wg_voice_stop(voice);
	}
}

bool WaveGraphBinauralPlayback::_is_playing() const {
	return voice && wgapi.wg_voice_is_playing(voice);
}

double WaveGraphBinauralPlayback::_get_playback_position() const {
	return voice ? wgapi.wg_voice_position(voice) : 0.0;
}

int32_t WaveGraphBinauralPlayback::_mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) {
	wgb::AuditScope audit;
	if (!voice || !binaural || !stream.is_valid() || p_frames <= 0) {
		return 0;
	}
	const wg_binaural_params p = stream->params();
	return wgapi.wg_voice_mix_binaural(voice, reinterpret_cast<float *>(p_buffer), p_frames, p_rate_scale, &p, binaural);
}

void WaveGraphBinauralPlayback::_set_parameter(const StringName &p_name, const Variant &p_value) {
	set_input(voice, p_name, p_value);
}

Variant WaveGraphBinauralPlayback::_get_parameter(const StringName &p_name) const {
	if (!voice || !wgapi.wg_voice_is_valid(voice)) {
		return Variant();
	}
	const CharString name = String(p_name).utf8();
	const int32_t i = wgapi.wg_voice_find_input(voice, name.get_data());
	return i < 0 ? Variant() : Variant(wgapi.wg_voice_get_input(voice, i));
}

void WaveGraphBinaural::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_graph", "graph"), &WaveGraphBinaural::set_graph);
	ClassDB::bind_method(D_METHOD("get_graph"), &WaveGraphBinaural::get_graph);
	ClassDB::bind_method(D_METHOD("set_azimuth", "degrees"), &WaveGraphBinaural::set_azimuth);
	ClassDB::bind_method(D_METHOD("get_azimuth"), &WaveGraphBinaural::get_azimuth);
	ClassDB::bind_method(D_METHOD("set_elevation", "degrees"), &WaveGraphBinaural::set_elevation);
	ClassDB::bind_method(D_METHOD("get_elevation"), &WaveGraphBinaural::get_elevation);
	ClassDB::bind_method(D_METHOD("set_distance", "metres"), &WaveGraphBinaural::set_distance);
	ClassDB::bind_method(D_METHOD("get_distance"), &WaveGraphBinaural::get_distance);
	ClassDB::bind_method(D_METHOD("set_spread", "spread"), &WaveGraphBinaural::set_spread);
	ClassDB::bind_method(D_METHOD("get_spread"), &WaveGraphBinaural::get_spread);
	ClassDB::bind_method(D_METHOD("set_width", "degrees"), &WaveGraphBinaural::set_width);
	ClassDB::bind_method(D_METHOD("get_width"), &WaveGraphBinaural::get_width);
	ClassDB::bind_method(D_METHOD("set_air", "air"), &WaveGraphBinaural::set_air);
	ClassDB::bind_method(D_METHOD("get_air"), &WaveGraphBinaural::get_air);
	ClassDB::bind_method(D_METHOD("set_from_positions", "listener", "source"), &WaveGraphBinaural::set_from_positions);
	ClassDB::bind_static_method("WaveGraphBinaural", D_METHOD("render", "graph", "azimuth", "elevation", "distance", "frames"), &WaveGraphBinaural::render);
	ClassDB::bind_static_method("WaveGraphBinaural", D_METHOD("hrtf_info"), &WaveGraphBinaural::hrtf_info);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "graph", PROPERTY_HINT_RESOURCE_TYPE, "WaveGraph"), "set_graph", "get_graph");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "azimuth", PROPERTY_HINT_RANGE, "-180,180,0.1,degrees"), "set_azimuth", "get_azimuth");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "elevation", PROPERTY_HINT_RANGE, "-90,90,0.1,degrees"), "set_elevation", "get_elevation");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "distance", PROPERTY_HINT_RANGE, "0,1000,0.01,or_greater,suffix:m"), "set_distance", "get_distance");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "spread", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_spread", "get_spread");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "width", PROPERTY_HINT_RANGE, "0,180,0.1,degrees"), "set_width", "get_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "air", PROPERTY_HINT_RANGE, "0,4,0.01"), "set_air", "get_air");
}

void WaveGraphBinaural::set_graph(const Ref<WaveGraph> &p_graph) {
	graph = p_graph;
	emit_changed();
}

Ref<WaveGraph> WaveGraphBinaural::get_graph() const {
	return graph;
}

void WaveGraphBinaural::set_azimuth(float p_v) {
	azimuth.store(p_v);
}
float WaveGraphBinaural::get_azimuth() const {
	return azimuth.load();
}
void WaveGraphBinaural::set_elevation(float p_v) {
	elevation.store(p_v);
}
float WaveGraphBinaural::get_elevation() const {
	return elevation.load();
}
void WaveGraphBinaural::set_distance(float p_v) {
	distance.store(std::max(0.0f, p_v));
}
float WaveGraphBinaural::get_distance() const {
	return distance.load();
}
void WaveGraphBinaural::set_spread(float p_v) {
	spread.store(std::clamp(p_v, 0.0f, 1.0f));
}
float WaveGraphBinaural::get_spread() const {
	return spread.load();
}
void WaveGraphBinaural::set_width(float p_v) {
	width.store(std::max(0.0f, p_v));
}
float WaveGraphBinaural::get_width() const {
	return width.load();
}
void WaveGraphBinaural::set_air(float p_v) {
	air.store(std::max(0.0f, p_v));
}
float WaveGraphBinaural::get_air() const {
	return air.load();
}

void WaveGraphBinaural::set_from_positions(const Transform3D &p_listener, const Vector3 &p_source) {
	float az, el, d;
	direction_of(p_listener, p_source, az, el, d);
	azimuth.store(az);
	elevation.store(el);
	distance.store(d);
}

wg_binaural_params WaveGraphBinaural::params() const {
	wg_binaural_params p = {};
	p.struct_size = sizeof(wg_binaural_params);
	p.azimuth = azimuth.load(std::memory_order_relaxed);
	p.elevation = elevation.load(std::memory_order_relaxed);
	p.distance = distance.load(std::memory_order_relaxed);
	p.spread = spread.load(std::memory_order_relaxed);
	p.gain = 1.0f;
	p.air = air.load(std::memory_order_relaxed);
	p.width = width.load(std::memory_order_relaxed);
	return p;
}

PackedFloat32Array WaveGraphBinaural::render(const Ref<WaveGraph> &p_graph, float p_azimuth, float p_elevation, float p_distance, int32_t p_frames) {
	PackedFloat32Array out;
	if (p_graph.is_null() || !p_graph->get_handle() || p_frames <= 0) {
		return out;
	}
	wgb::sync_mix_rate();
	wg_voice *v = wgapi.wg_voice_create(p_graph->get_handle());
	wg_binaural *b = wgapi.wg_binaural_create(AudioServer::get_singleton()->get_mix_rate());
	if (!v || !b) {
		return out;
	}
	wgapi.wg_voice_start(v);
	out.resize(int64_t(p_frames) * 2);
	wg_binaural_params p = {};
	p.struct_size = sizeof(p);
	p.azimuth = p_azimuth;
	p.elevation = p_elevation;
	p.distance = p_distance;
	p.gain = 1.0f;
	p.air = 1.0f;
	float *dst = out.ptrw();
	for (int32_t off = 0; off < p_frames; off += 512) {
		wgapi.wg_voice_mix_binaural(v, dst + size_t(off) * 2, std::min(512, p_frames - off), 1.0f, &p, b);
	}
	wgapi.wg_binaural_destroy(b);
	wgapi.wg_voice_destroy(v);
	return out;
}

Dictionary WaveGraphBinaural::hrtf_info() {
	wgb::Text t;
	wgapi.wg_hrtf_info(t.get());
	return parse_json(t);
}

Ref<AudioStreamPlayback> WaveGraphBinaural::_instantiate_playback() const {
	Ref<WaveGraphBinauralPlayback> playback;
	playback.instantiate();
	playback->stream = Ref<WaveGraphBinaural>(const_cast<WaveGraphBinaural *>(this));
	if (graph.is_valid() && graph->get_handle()) {
		wgb::sync_mix_rate();
		playback->graph = graph;
		playback->voice = wgapi.wg_voice_create(graph->get_handle());
		playback->binaural = wgapi.wg_binaural_create(AudioServer::get_singleton()->get_mix_rate());
	}
	return playback;
}

String WaveGraphBinaural::_get_stream_name() const {
	return graph.is_valid() ? graph->_get_stream_name() : String("WaveGraphBinaural");
}

double WaveGraphBinaural::_get_length() const {
	return 0.0;
}

bool WaveGraphBinaural::_is_monophonic() const {
	return false;
}

TypedArray<Dictionary> WaveGraphBinaural::_get_parameter_list() const {
	return graph.is_valid() ? graph->_get_parameter_list() : TypedArray<Dictionary>();
}

// ---------------------------------------------------------------------------
// WaveGraphAmbisonic

WaveGraphAmbisonicPlayback::~WaveGraphAmbisonicPlayback() {
	if (stream.is_valid()) {
		stream->unregister_playback(this);
	}
	if (bed) {
		wgapi.wg_ambi_bed_destroy(bed);
	}
}

void WaveGraphAmbisonicPlayback::_start(double p_from_pos) {
	if (bed && stream.is_valid()) {
		wgapi.wg_ambi_bed_set_clip(bed, stream->clip, stream->loop ? 1 : 0);
		frames_played.store(0);
		playing.store(true);
	}
}

void WaveGraphAmbisonicPlayback::_stop() {
	playing.store(false);
}

bool WaveGraphAmbisonicPlayback::_is_playing() const {
	return playing.load();
}

double WaveGraphAmbisonicPlayback::_get_playback_position() const {
	return double(frames_played.load()) / rate;
}

int32_t WaveGraphAmbisonicPlayback::_mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) {
	wgb::AuditScope audit;
	if (!bed || !playing.load(std::memory_order_relaxed) || p_frames <= 0) {
		return 0;
	}
	const int32_t got = wgapi.wg_ambi_bed_play(bed, reinterpret_cast<float *>(p_buffer), p_frames);
	frames_played.fetch_add(got, std::memory_order_relaxed);
	if (got < p_frames) {
		playing.store(false, std::memory_order_relaxed);
	}
	return got;
}

void WaveGraphAmbisonic::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_file", "path"), &WaveGraphAmbisonic::set_file);
	ClassDB::bind_method(D_METHOD("get_file"), &WaveGraphAmbisonic::get_file);
	ClassDB::bind_method(D_METHOD("set_output", "output"), &WaveGraphAmbisonic::set_output);
	ClassDB::bind_method(D_METHOD("get_output"), &WaveGraphAmbisonic::get_output);
	ClassDB::bind_method(D_METHOD("set_loop", "loop"), &WaveGraphAmbisonic::set_loop);
	ClassDB::bind_method(D_METHOD("get_loop"), &WaveGraphAmbisonic::get_loop);
	ClassDB::bind_method(D_METHOD("set_gain", "gain"), &WaveGraphAmbisonic::set_gain);
	ClassDB::bind_method(D_METHOD("get_gain"), &WaveGraphAmbisonic::get_gain);
	ClassDB::bind_method(D_METHOD("get_order"), &WaveGraphAmbisonic::get_order);
	ClassDB::bind_method(D_METHOD("get_clip_length"), &WaveGraphAmbisonic::get_clip_length);
	ClassDB::bind_method(D_METHOD("get_load_error"), &WaveGraphAmbisonic::get_load_error);
	ClassDB::bind_method(D_METHOD("set_listener", "basis"), &WaveGraphAmbisonic::set_listener);
	ClassDB::bind_method(D_METHOD("get_listener"), &WaveGraphAmbisonic::get_listener);
	ClassDB::bind_method(D_METHOD("set_rotation_degrees", "yaw", "pitch", "roll"), &WaveGraphAmbisonic::set_rotation_degrees);
	ClassDB::bind_method(D_METHOD("render", "frames"), &WaveGraphAmbisonic::render);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "file", PROPERTY_HINT_FILE, "*.wav,*.flac,*.ogg"), "set_file", "get_file");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "output", PROPERTY_HINT_ENUM, "Binaural,Stereo"), "set_output", "get_output");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "loop"), "set_loop", "get_loop");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "gain", PROPERTY_HINT_RANGE, "0,4,0.01"), "set_gain", "get_gain");

	BIND_ENUM_CONSTANT(OUTPUT_BINAURAL);
	BIND_ENUM_CONSTANT(OUTPUT_STEREO);
}

WaveGraphAmbisonic::~WaveGraphAmbisonic() {
	if (clip) {
		wgapi.wg_ambi_clip_release(clip);
	}
}

void WaveGraphAmbisonic::reload() {
	if (clip) {
		wgapi.wg_ambi_clip_release(clip);
		clip = nullptr;
	}
	load_error = String();
	if (file.is_empty() || !wgb::runtime_loaded()) {
		return;
	}
	wgb::sync_mix_rate();
	const double rate = AudioServer::get_singleton()->get_mix_rate();
	wgb::Text err;
	if (file.to_lower().ends_with(".wav")) {
		// Through Godot's FileAccess: works inside an exported .pck too.
		const PackedByteArray bytes = FileAccess::get_file_as_bytes(file);
		std::vector<float> samples;
		int32_t channels = 0;
		double from_rate = 0.0;
		String e;
		if (bytes.is_empty()) {
			load_error = "can't read " + file;
			return;
		}
		if (!read_wav(bytes, samples, channels, from_rate, e)) {
			load_error = e;
			return;
		}
		clip = wgapi.wg_ambix_from_samples(samples.data(), channels > 0 ? int64_t(samples.size()) / channels : 0, channels, from_rate, rate, err.get());
	} else {
		const String path = file.begins_with("res://") || file.begins_with("user://") ? ProjectSettings::get_singleton()->globalize_path(file) : file;
		const CharString p = path.utf8();
		clip = wgapi.wg_ambix_load(p.get_data(), rate, err.get());
	}
	if (!clip) {
		load_error = err.string();
		return;
	}
	clip_rate = rate;
}

void WaveGraphAmbisonic::set_file(const String &p_path) {
	file = p_path;
	reload();
	emit_changed();
}

String WaveGraphAmbisonic::get_file() const {
	return file;
}

void WaveGraphAmbisonic::set_output(Output p_output) {
	output = p_output == OUTPUT_STEREO ? 1 : 0;
	emit_changed();
}

WaveGraphAmbisonic::Output WaveGraphAmbisonic::get_output() const {
	return output == 1 ? OUTPUT_STEREO : OUTPUT_BINAURAL;
}

void WaveGraphAmbisonic::set_loop(bool p_loop) {
	loop = p_loop;
}

bool WaveGraphAmbisonic::get_loop() const {
	return loop;
}

void WaveGraphAmbisonic::set_gain(float p_gain) {
	gain = std::max(0.0f, p_gain);
	std::lock_guard<std::mutex> lock(playbacks_mutex);
	for (WaveGraphAmbisonicPlayback *pb : playbacks) {
		wgapi.wg_ambi_bed_set_gain(pb->bed, gain);
	}
}

float WaveGraphAmbisonic::get_gain() const {
	return gain;
}

int32_t WaveGraphAmbisonic::get_order() const {
	int32_t order = 0;
	if (clip) {
		wgapi.wg_ambi_clip_info(clip, &order, nullptr, nullptr);
	}
	return order;
}

double WaveGraphAmbisonic::get_clip_length() const {
	int64_t frames = 0;
	double rate = 0.0;
	if (clip) {
		wgapi.wg_ambi_clip_info(clip, nullptr, &frames, &rate);
	}
	return rate > 0.0 ? double(frames) / rate : 0.0;
}

String WaveGraphAmbisonic::get_load_error() const {
	return load_error;
}

static void basis_rows(const Basis &p_basis, float r_rows[3][3]) {
	// The listener's right (x), up (y) and back (z) axes in world space.
	for (int32_t a = 0; a < 3; a++) {
		const Vector3 axis = p_basis.get_column(a);
		r_rows[a][0] = float(axis.x);
		r_rows[a][1] = float(axis.y);
		r_rows[a][2] = float(axis.z);
	}
}

void WaveGraphAmbisonic::set_listener(const Basis &p_basis) {
	listener = p_basis.orthonormalized();
	float rows[3][3];
	basis_rows(listener, rows);
	std::lock_guard<std::mutex> lock(playbacks_mutex);
	for (WaveGraphAmbisonicPlayback *pb : playbacks) {
		wgapi.wg_ambi_bed_set_listener(pb->bed, rows);
	}
}

Basis WaveGraphAmbisonic::get_listener() const {
	return listener;
}

void WaveGraphAmbisonic::set_rotation_degrees(float p_yaw, float p_pitch, float p_roll) {
	// Yaw + turns right (Godot's y rotation is + to the left), pitch + up, roll + right.
	set_listener(Basis::from_euler(Vector3(Math::deg_to_rad(p_pitch), Math::deg_to_rad(-p_yaw), Math::deg_to_rad(-p_roll)), EULER_ORDER_YXZ));
}

PackedFloat32Array WaveGraphAmbisonic::render(int32_t p_frames) {
	PackedFloat32Array out;
	const int32_t order = get_order();
	if (!clip || order <= 0 || p_frames <= 0) {
		return out;
	}
	wg_ambi_bed *bed = wgapi.wg_ambi_bed_create(order, output == 1 ? WG_LAYOUT_STEREO : WG_TARGET_BINAURAL, clip_rate);
	if (!bed) {
		return out;
	}
	float rows[3][3];
	basis_rows(listener, rows);
	wgapi.wg_ambi_bed_set_listener(bed, rows);
	wgapi.wg_ambi_bed_set_gain(bed, gain);
	wgapi.wg_ambi_bed_set_clip(bed, clip, loop ? 1 : 0);
	out.resize(int64_t(p_frames) * 2);
	float *dst = out.ptrw();
	for (int32_t off = 0; off < p_frames; off += 512) {
		wgapi.wg_ambi_bed_play(bed, dst + size_t(off) * 2, std::min(512, p_frames - off));
	}
	wgapi.wg_ambi_bed_destroy(bed);
	return out;
}

void WaveGraphAmbisonic::unregister_playback(WaveGraphAmbisonicPlayback *p_playback) const {
	std::lock_guard<std::mutex> lock(playbacks_mutex);
	playbacks.erase(p_playback);
}

Ref<AudioStreamPlayback> WaveGraphAmbisonic::_instantiate_playback() const {
	Ref<WaveGraphAmbisonicPlayback> playback;
	playback.instantiate();
	playback->stream = Ref<WaveGraphAmbisonic>(const_cast<WaveGraphAmbisonic *>(this));
	const int32_t order = get_order();
	if (clip && order > 0) {
		playback->rate = clip_rate;
		playback->bed = wgapi.wg_ambi_bed_create(order, output == 1 ? WG_LAYOUT_STEREO : WG_TARGET_BINAURAL, clip_rate);
		if (playback->bed) {
			float rows[3][3];
			basis_rows(listener, rows);
			wgapi.wg_ambi_bed_set_listener(playback->bed, rows);
			wgapi.wg_ambi_bed_set_gain(playback->bed, gain);
			std::lock_guard<std::mutex> lock(playbacks_mutex);
			playbacks.insert(playback.ptr());
		}
	}
	return playback;
}

String WaveGraphAmbisonic::_get_stream_name() const {
	return file.get_file();
}

double WaveGraphAmbisonic::_get_length() const {
	return get_clip_length();
}

bool WaveGraphAmbisonic::_is_monophonic() const {
	return false;
}

// ---------------------------------------------------------------------------
// WaveGraphObjectOutput

void WaveGraphObjectOutput::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_device", "device"), &WaveGraphObjectOutput::set_device);
	ClassDB::bind_method(D_METHOD("get_device"), &WaveGraphObjectOutput::get_device);
	ClassDB::bind_method(D_METHOD("set_bed_layout", "layout"), &WaveGraphObjectOutput::set_bed_layout);
	ClassDB::bind_method(D_METHOD("get_bed_layout"), &WaveGraphObjectOutput::get_bed_layout);
	ClassDB::bind_method(D_METHOD("set_max_objects", "count"), &WaveGraphObjectOutput::set_max_objects);
	ClassDB::bind_method(D_METHOD("get_max_objects"), &WaveGraphObjectOutput::get_max_objects);
	ClassDB::bind_method(D_METHOD("set_capture_seconds", "seconds"), &WaveGraphObjectOutput::set_capture_seconds);
	ClassDB::bind_method(D_METHOD("get_capture_seconds"), &WaveGraphObjectOutput::get_capture_seconds);
	ClassDB::bind_method(D_METHOD("set_null_realtime", "realtime"), &WaveGraphObjectOutput::set_null_realtime);
	ClassDB::bind_method(D_METHOD("get_null_realtime"), &WaveGraphObjectOutput::get_null_realtime);
	ClassDB::bind_method(D_METHOD("set_null_objects", "count"), &WaveGraphObjectOutput::set_null_objects);
	ClassDB::bind_method(D_METHOD("get_null_objects"), &WaveGraphObjectOutput::get_null_objects);
	ClassDB::bind_method(D_METHOD("set_listener_path", "path"), &WaveGraphObjectOutput::set_listener_path);
	ClassDB::bind_method(D_METHOD("get_listener_path"), &WaveGraphObjectOutput::get_listener_path);
	ClassDB::bind_method(D_METHOD("open"), &WaveGraphObjectOutput::open);
	ClassDB::bind_method(D_METHOD("close"), &WaveGraphObjectOutput::close);
	ClassDB::bind_method(D_METHOD("is_open"), &WaveGraphObjectOutput::is_open);
	ClassDB::bind_method(D_METHOD("get_last_error"), &WaveGraphObjectOutput::get_last_error);
	ClassDB::bind_method(D_METHOD("play", "graph", "node", "params"), &WaveGraphObjectOutput::play, DEFVAL(Variant()), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("stop", "id"), &WaveGraphObjectOutput::stop);
	ClassDB::bind_method(D_METHOD("stop_all"), &WaveGraphObjectOutput::stop_all);
	ClassDB::bind_method(D_METHOD("set_object", "id", "params"), &WaveGraphObjectOutput::set_object);
	ClassDB::bind_method(D_METHOD("is_object", "id"), &WaveGraphObjectOutput::is_object);
	ClassDB::bind_method(D_METHOD("is_playing", "id"), &WaveGraphObjectOutput::is_playing);
	ClassDB::bind_method(D_METHOD("set_parameter", "id", "name", "value"), &WaveGraphObjectOutput::set_parameter);
	ClassDB::bind_method(D_METHOD("get_info"), &WaveGraphObjectOutput::get_info);
	ClassDB::bind_method(D_METHOD("get_stats"), &WaveGraphObjectOutput::get_stats);
	ClassDB::bind_method(D_METHOD("export_adm", "path"), &WaveGraphObjectOutput::export_adm);
	ClassDB::bind_static_method("WaveGraphObjectOutput", D_METHOD("probe", "device"), &WaveGraphObjectOutput::probe);
	ClassDB::bind_static_method("WaveGraphObjectOutput", D_METHOD("inspect_adm", "path"), &WaveGraphObjectOutput::inspect_adm);

	ADD_SIGNAL(MethodInfo("finished", PropertyInfo(Variant::INT, "id")));

	ADD_PROPERTY(PropertyInfo(Variant::INT, "device", PROPERTY_HINT_ENUM, "Null (no sound),Windows spatial audio"), "set_device", "get_device");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "bed_layout", PROPERTY_HINT_ENUM, "Stereo,5.1,7.1,7.1.4"), "set_bed_layout", "get_bed_layout");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_objects", PROPERTY_HINT_RANGE, "0,128"), "set_max_objects", "get_max_objects");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "listener_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_listener_path", "get_listener_path");
	ADD_GROUP("Null device", "null_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "null_realtime"), "set_null_realtime", "get_null_realtime");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "null_objects", PROPERTY_HINT_RANGE, "0,128"), "set_null_objects", "get_null_objects");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "capture_seconds", PROPERTY_HINT_RANGE, "0,600,0.1"), "set_capture_seconds", "get_capture_seconds");

	BIND_ENUM_CONSTANT(DEVICE_NULL);
	BIND_ENUM_CONSTANT(DEVICE_WINDOWS_SPATIAL);
}

WaveGraphObjectOutput::~WaveGraphObjectOutput() {
	close();
}

void WaveGraphObjectOutput::_notification(int p_what) {
	if (p_what == NOTIFICATION_READY) {
		set_process(true);
	} else if (p_what == NOTIFICATION_PROCESS) {
		if (scene) {
			update_positions();
			collect();
		}
	} else if (p_what == NOTIFICATION_EXIT_TREE || p_what == NOTIFICATION_PREDELETE) {
		close();
	}
}

void WaveGraphObjectOutput::set_device(Device p_device) {
	device = p_device;
}
WaveGraphObjectOutput::Device WaveGraphObjectOutput::get_device() const {
	return device;
}
void WaveGraphObjectOutput::set_bed_layout(int32_t p_layout) {
	bed_layout = std::clamp(p_layout, 0, WG_LAYOUT_COUNT - 1);
}
int32_t WaveGraphObjectOutput::get_bed_layout() const {
	return bed_layout;
}
void WaveGraphObjectOutput::set_max_objects(int32_t p_count) {
	max_objects = std::clamp(p_count, 0, 128);
}
int32_t WaveGraphObjectOutput::get_max_objects() const {
	return max_objects;
}
void WaveGraphObjectOutput::set_capture_seconds(double p_seconds) {
	capture_seconds = std::max(0.0, p_seconds);
}
double WaveGraphObjectOutput::get_capture_seconds() const {
	return capture_seconds;
}
void WaveGraphObjectOutput::set_null_realtime(bool p_realtime) {
	null_realtime = p_realtime;
}
bool WaveGraphObjectOutput::get_null_realtime() const {
	return null_realtime;
}
void WaveGraphObjectOutput::set_null_objects(int32_t p_count) {
	null_objects = std::clamp(p_count, 0, 128);
}
int32_t WaveGraphObjectOutput::get_null_objects() const {
	return null_objects;
}
void WaveGraphObjectOutput::set_listener_path(const NodePath &p_path) {
	listener_path = p_path;
}
NodePath WaveGraphObjectOutput::get_listener_path() const {
	return listener_path;
}

Error WaveGraphObjectOutput::open() {
	close();
	last_error = String();
	if (!wgb::runtime_loaded()) {
		last_error = "the WaveGraph runtime isn't loaded";
		return ERR_UNAVAILABLE;
	}
	wgb::sync_mix_rate();
	wg_scene_desc d = {};
	d.struct_size = sizeof(d);
	d.bed_layout = bed_layout;
	d.max_objects = max_objects;
	d.max_frames = 2048;
	d.rate = AudioServer::get_singleton()->get_mix_rate();
	scene = wgapi.wg_scene_create(&d);
	if (!scene) {
		last_error = "can't make the object scene";
		return FAILED;
	}
	wg_object_output_desc od = {};
	od.struct_size = sizeof(od);
	od.device = int32_t(device);
	od.null_rate = 48000.0;
	od.null_period = 480;
	od.null_realtime = null_realtime ? 1 : 0;
	od.null_objects = null_objects;
	od.capture_seconds = capture_seconds;
	wgb::Text err;
	output = wgapi.wg_object_output_open(scene, &od, err.get());
	if (!output) {
		last_error = err.string();
		wgapi.wg_scene_destroy(scene);
		scene = nullptr;
		return ERR_CANT_OPEN;
	}
	return OK;
}

void WaveGraphObjectOutput::close() {
	if (output) {
		wgapi.wg_object_output_close(output);
		output = nullptr;
	}
	if (scene) {
		wgapi.wg_scene_destroy(scene);
		scene = nullptr;
	}
	for (auto &kv : sounds) {
		if (kv.second.voice) {
			wgapi.wg_voice_destroy(kv.second.voice);
		}
	}
	sounds.clear();
}

bool WaveGraphObjectOutput::is_open() const {
	return output != nullptr;
}

String WaveGraphObjectOutput::get_last_error() const {
	return last_error;
}

static void params_from(const Dictionary &p_d, wg_object_params &r_p) {
	if (p_d.has("gain")) {
		r_p.gain = float(p_d["gain"]);
	}
	if (p_d.has("volume_db")) {
		r_p.gain = float(std::pow(10.0, double(p_d["volume_db"]) / 20.0));
	}
	if (p_d.has("spread")) {
		r_p.spread = std::clamp(float(p_d["spread"]), 0.0f, 1.0f);
	}
	if (p_d.has("priority")) {
		r_p.priority = int32_t(p_d["priority"]);
	}
	if (p_d.has("azimuth")) {
		r_p.azimuth = float(p_d["azimuth"]);
	}
	if (p_d.has("elevation")) {
		r_p.elevation = float(p_d["elevation"]);
	}
	if (p_d.has("distance")) {
		r_p.distance = std::max(0.0f, float(p_d["distance"]));
	}
}

int32_t WaveGraphObjectOutput::play(const Ref<WaveGraph> &p_graph, Node3D *p_node, const Dictionary &p_params) {
	if (!scene || p_graph.is_null() || !p_graph->get_handle()) {
		last_error = scene ? "needs a compiled WaveGraph" : "open() the output first";
		return 0;
	}
	wg_voice *v = wgapi.wg_voice_create(p_graph->get_handle());
	if (!v) {
		last_error = "can't make a voice";
		return 0;
	}
	Sound s;
	s.graph = p_graph;
	s.voice = v;
	s.params.struct_size = sizeof(wg_object_params);
	s.params.gain = 1.0f;
	params_from(p_params, s.params);
	if (p_node) {
		s.node = p_node->get_instance_id();
		s.follow = true;
		float az, el, d;
		direction_of(listener_transform(), p_node->get_global_position(), az, el, d);
		s.params.azimuth = az;
		s.params.elevation = el;
		s.params.distance = d;
	}
	wgapi.wg_voice_start(v);
	const int32_t id = wgapi.wg_scene_add_voice(scene, v, WG_SOURCE_OBJECT);
	if (id == 0) {
		wgapi.wg_voice_destroy(v);
		last_error = "the scene is full (256 sounds)";
		return 0;
	}
	wgapi.wg_scene_set(scene, id, &s.params);
	s.id = id;
	sounds[id] = s;
	return id;
}

void WaveGraphObjectOutput::stop(int32_t p_id) {
	auto it = sounds.find(p_id);
	if (it != sounds.end() && scene && !it->second.removing) {
		it->second.removing = true;
		wgapi.wg_scene_remove(scene, p_id);
	}
}

void WaveGraphObjectOutput::stop_all() {
	for (auto &kv : sounds) {
		stop(kv.first);
	}
}

void WaveGraphObjectOutput::set_object(int32_t p_id, const Dictionary &p_params) {
	auto it = sounds.find(p_id);
	if (it == sounds.end() || !scene) {
		return;
	}
	params_from(p_params, it->second.params);
	if (p_params.has("azimuth") || p_params.has("elevation")) {
		it->second.follow = false;
	}
	if (p_params.has("position")) {
		float az, el, d;
		direction_of(listener_transform(), Vector3(p_params["position"]), az, el, d);
		it->second.params.azimuth = az;
		it->second.params.elevation = el;
		it->second.params.distance = d;
		it->second.follow = false;
	}
	wgapi.wg_scene_set(scene, p_id, &it->second.params);
}

bool WaveGraphObjectOutput::is_object(int32_t p_id) const {
	return scene && wgapi.wg_scene_is_object(scene, p_id) != 0;
}

bool WaveGraphObjectOutput::is_playing(int32_t p_id) const {
	return sounds.count(p_id) > 0;
}

void WaveGraphObjectOutput::set_parameter(int32_t p_id, const StringName &p_name, const Variant &p_value) {
	auto it = sounds.find(p_id);
	if (it != sounds.end()) {
		set_input(it->second.voice, p_name, p_value);
	}
}

Transform3D WaveGraphObjectOutput::listener_transform() const {
	if (!listener_path.is_empty() && is_inside_tree()) {
		Node3D *n = Object::cast_to<Node3D>(get_node_or_null(listener_path));
		if (n) {
			return n->get_global_transform();
		}
	}
	if (is_inside_tree() && get_viewport()) {
		Camera3D *cam = get_viewport()->get_camera_3d();
		if (cam) {
			return cam->get_global_transform();
		}
	}
	return Transform3D();
}

void WaveGraphObjectOutput::update_positions() {
	const Transform3D listener = listener_transform();
	for (auto &kv : sounds) {
		Sound &s = kv.second;
		if (!s.follow || s.removing) {
			continue;
		}
		Node3D *n = Object::cast_to<Node3D>(ObjectDB::get_instance(s.node));
		if (!n || !n->is_inside_tree()) {
			stop(kv.first); // the node is gone: the sound fades out
			continue;
		}
		float az, el, d;
		direction_of(listener, n->get_global_position(), az, el, d);
		s.params.azimuth = az;
		s.params.elevation = el;
		s.params.distance = d;
		wgapi.wg_scene_set(scene, kv.first, &s.params);
	}
}

void WaveGraphObjectOutput::collect() {
	int32_t ids[64];
	int32_t n;
	while ((n = wgapi.wg_scene_collect(scene, ids, 64)) > 0) {
		for (int32_t i = 0; i < n; i++) {
			auto it = sounds.find(ids[i]);
			if (it != sounds.end()) {
				if (it->second.voice) {
					wgapi.wg_voice_destroy(it->second.voice);
				}
				sounds.erase(it);
			}
			emit_signal("finished", ids[i]);
		}
	}
}

Dictionary WaveGraphObjectOutput::get_info() const {
	if (!output) {
		Dictionary d;
		d["state"] = "closed";
		d["error"] = last_error;
		return d;
	}
	wgb::Text t;
	wgapi.wg_object_output_info(output, t.get());
	return parse_json(t);
}

Dictionary WaveGraphObjectOutput::get_stats() const {
	if (!scene) {
		return Dictionary();
	}
	wgb::Text t;
	wgapi.wg_scene_stats(scene, t.get());
	Dictionary d = parse_json(t);
	d["sounds"] = int64_t(sounds.size());
	return d;
}

Dictionary WaveGraphObjectOutput::export_adm(const String &p_path) const {
	Dictionary r;
	if (!output) {
		r["error"] = "the output isn't open";
		return r;
	}
	const String path = p_path.begins_with("res://") || p_path.begins_with("user://") ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	const CharString p = path.utf8();
	wgb::Text t;
	const int32_t code = wgapi.wg_object_output_export_adm(output, p.get_data(), t.get());
	if (code != WG_OK) {
		r["error"] = t.string();
		return r;
	}
	return parse_json(t);
}

Dictionary WaveGraphObjectOutput::probe(Device p_device) {
	wgb::Text t;
	wgapi.wg_object_output_probe(int32_t(p_device), t.get());
	return parse_json(t);
}

Dictionary WaveGraphObjectOutput::inspect_adm(const String &p_path) {
	const String path = p_path.begins_with("res://") || p_path.begins_with("user://") ? ProjectSettings::get_singleton()->globalize_path(p_path) : p_path;
	const CharString p = path.utf8();
	wgb::Text t;
	Dictionary r;
	if (wgapi.wg_adm_inspect(p.get_data(), t.get()) != WG_OK) {
		r["error"] = t.string();
		return r;
	}
	return parse_json(t);
}
