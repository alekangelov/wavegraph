// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — interactive music, forwarded to the WaveGraph runtime.

#include "wave_graph_music.h"

#include "wave_graph.h"

#include "audit.h"
#include "live_link.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

using namespace godot;
using wgb::args;

// ---------------------------------------------------------------------------
// Captures (README "Captures"): music commands, main thread only.

namespace {

void record_music(const char *p_kind, const String &p_music, const String &p_input, const Variant &p_value) {
	if (!live_link::recording() || p_music.is_empty()) {
		return;
	}
	OS *os = OS::get_singleton();
	if (!os || os->get_thread_caller_id() != os->get_main_thread_id()) {
		return;
	}
	Dictionary f;
	f["music"] = p_music;
	if (!p_input.is_empty()) {
		f["input"] = p_input;
	}
	if (p_value.get_type() != Variant::NIL) {
		f["value"] = p_value;
	}
	live_link::record_event(p_kind, f);
}

// A runtime tempo push, for captures (core docs/capture.md: music_tempo).
void record_tempo(const String &p_music, double p_bpm, double p_ramp) {
	OS *os = OS::get_singleton();
	if (!os || os->get_thread_caller_id() != os->get_main_thread_id()) {
		return;
	}
	Dictionary f;
	f["music"] = p_music;
	f["value"] = p_bpm;
	f["ramp"] = p_ramp;
	live_link::record_event("music_tempo", f);
}

} // namespace

// ---------------------------------------------------------------------------
// Playback

WaveGraphMusicPlayback::~WaveGraphMusicPlayback() {
	if (voice) {
		wgapi.wg_music_voice_destroy(voice);
		voice = nullptr;
	}
}

Variant WaveGraphMusicPlayback::call_runtime(const char *p_method, const Array &p_args) const {
	ERR_FAIL_NULL_V(voice, Variant());
	wgb::Text out;
	const std::string a = wgb::encode(p_args);
	const int32_t err = wgapi.wg_music_voice_call(voice, p_method, a.c_str(), out.get());
	ERR_FAIL_COND_V_MSG(err != WG_OK, Variant(), String("WaveGraph runtime: ") + p_method + String(" failed."));
	return wgb::decode(out.c_str());
}

void WaveGraphMusicPlayback::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_state", "state"), &WaveGraphMusicPlayback::set_state);
	ClassDB::bind_method(D_METHOD("get_state"), &WaveGraphMusicPlayback::get_state);
	ClassDB::bind_method(D_METHOD("play_stinger", "stinger"), &WaveGraphMusicPlayback::play_stinger);
	ClassDB::bind_method(D_METHOD("get_position"), &WaveGraphMusicPlayback::get_position);
	ClassDB::bind_method(D_METHOD("set_tempo", "bpm", "ramp_seconds"), &WaveGraphMusicPlayback::set_tempo, DEFVAL(0.0));
}

void WaveGraphMusicPlayback::set_state(const String &p_state) {
	record_music("music_state", stream.is_valid() ? stream->get_path() : String(), String(), p_state);
	call_runtime("set_state", args(p_state));
}

String WaveGraphMusicPlayback::get_state() const {
	return call_runtime("get_state");
}

void WaveGraphMusicPlayback::play_stinger(const String &p_stinger) {
	record_music("stinger", stream.is_valid() ? stream->get_path() : String(), String(), p_stinger);
	call_runtime("play_stinger", args(p_stinger));
}

Dictionary WaveGraphMusicPlayback::get_position() const {
	return call_runtime("get_position");
}

void WaveGraphMusicPlayback::set_tempo(double p_bpm, double p_ramp_seconds) {
	if (voice) {
		record_tempo(stream.is_valid() ? stream->get_path() : String(), p_bpm, p_ramp_seconds);
		wgapi.wg_music_voice_set_tempo(voice, p_bpm, p_ramp_seconds);
	}
}

void WaveGraphMusicPlayback::_start(double p_from_pos) {
	if (voice) {
		record_music("music_play", stream.is_valid() ? stream->get_path() : String(), String(), Variant());
		wgapi.wg_music_voice_start(voice);
	}
}

void WaveGraphMusicPlayback::_stop() {
	if (voice) {
		record_music("music_stop", stream.is_valid() ? stream->get_path() : String(), String(), Variant());
		wgapi.wg_music_voice_stop(voice);
	}
}

bool WaveGraphMusicPlayback::_is_playing() const {
	return voice && wgapi.wg_music_voice_is_playing(voice);
}

int32_t WaveGraphMusicPlayback::_get_loop_count() const {
	return 0;
}

double WaveGraphMusicPlayback::_get_playback_position() const {
	return voice ? wgapi.wg_music_voice_position(voice) : 0.0;
}

void WaveGraphMusicPlayback::_seek(double p_position) {
	// Interactive music has no single timeline to seek in.
}

int32_t WaveGraphMusicPlayback::_mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) {
	wgb::AuditScope audit;
	if (!voice) {
		return 0;
	}
	return wgapi.wg_music_voice_mix(voice, reinterpret_cast<float *>(p_buffer), p_frames, p_rate_scale);
}

void WaveGraphMusicPlayback::_set_parameter(const StringName &p_name, const Variant &p_value) {
	if (voice) {
		record_music("music_param", stream.is_valid() ? stream->get_path() : String(), String(p_name), double(p_value));
		call_runtime("set_parameter", args(String(p_name), double(p_value)));
	}
}

Variant WaveGraphMusicPlayback::_get_parameter(const StringName &p_name) const {
	return voice ? call_runtime("get_parameter", args(String(p_name))) : Variant();
}

// ---------------------------------------------------------------------------
// WaveGraphMusic

WaveGraphMusic::WaveGraphMusic() {
	if (wgb::runtime_loaded()) {
		handle = wgapi.wg_music_create(wgb::rt(), static_cast<Object *>(this));
	}
}

WaveGraphMusic::~WaveGraphMusic() {
	if (handle) {
		wgapi.wg_music_release(handle);
		handle = nullptr;
	}
}

Variant WaveGraphMusic::call_runtime(const char *p_method, const Array &p_args) const {
	ERR_FAIL_NULL_V_MSG(handle, Variant(), "WaveGraphMusic: the runtime isn't loaded.");
	wgb::sync_mix_rate();
	const CharString path = get_path().utf8();
	wgapi.wg_music_set_path(handle, path.get_data());
	wgb::Text out;
	const std::string a = wgb::encode(p_args);
	const int32_t err = wgapi.wg_music_call(handle, p_method, a.c_str(), out.get());
	ERR_FAIL_COND_V_MSG(err != WG_OK, Variant(), String("WaveGraph runtime: ") + p_method + String(" failed (") + String::num_int64(err) + String(")."));
	return wgb::decode(out.c_str());
}

void WaveGraphMusic::set_bpm(double p_bpm) { call_runtime("set_bpm", args(p_bpm)); }
double WaveGraphMusic::get_bpm() const { return call_runtime("get_bpm"); }
void WaveGraphMusic::set_beats_per_bar(int32_t p_beats) { call_runtime("set_beats_per_bar", args(p_beats)); }
int32_t WaveGraphMusic::get_beats_per_bar() const { return call_runtime("get_beats_per_bar"); }
void WaveGraphMusic::set_beat_unit(int32_t p_unit) { call_runtime("set_beat_unit", args(p_unit)); }
int32_t WaveGraphMusic::get_beat_unit() const { return call_runtime("get_beat_unit"); }
void WaveGraphMusic::set_initial_state(const String &p_state) { call_runtime("set_initial_state", args(p_state)); }
String WaveGraphMusic::get_initial_state() const { return call_runtime("get_initial_state"); }
void WaveGraphMusic::set_follow_group(const String &p_group) { call_runtime("set_follow_group", args(p_group)); }
String WaveGraphMusic::get_follow_group() const { return call_runtime("get_follow_group"); }
void WaveGraphMusic::set_follow_parameters(bool p_follow) { call_runtime("set_follow_parameters", args(p_follow)); }
bool WaveGraphMusic::get_follow_parameters() const { return call_runtime("get_follow_parameters"); }
void WaveGraphMusic::set_random_seed(int64_t p_seed) { call_runtime("set_random_seed", args(p_seed)); }
int64_t WaveGraphMusic::get_random_seed() const { return call_runtime("get_random_seed"); }

bool WaveGraphMusic::add_segment(const String &p_name, int32_t p_bars) { return call_runtime("add_segment", args(p_name, p_bars)); }
void WaveGraphMusic::remove_segment(const String &p_name) { call_runtime("remove_segment", args(p_name)); }
bool WaveGraphMusic::rename_segment(const String &p_old, const String &p_new) { return call_runtime("rename_segment", args(p_old, p_new)); }
bool WaveGraphMusic::move_segment(const String &p_name, int32_t p_index) { return call_runtime("move_segment", args(p_name, p_index)); }
bool WaveGraphMusic::has_segment(const String &p_name) const { return call_runtime("has_segment", args(p_name)); }
PackedStringArray WaveGraphMusic::get_segment_names() const { return call_runtime("get_segment_names"); }
Dictionary WaveGraphMusic::get_segment(const String &p_name) const { return call_runtime("get_segment", args(p_name)); }
bool WaveGraphMusic::set_segment_property(const String &p_name, const String &p_key, const Variant &p_value) { return call_runtime("set_segment_property", args(p_name, p_key, p_value)); }
PackedFloat64Array WaveGraphMusic::get_segment_beat_times(const String &p_name) const { return call_runtime("get_segment_beat_times", args(p_name)); }
bool WaveGraphMusic::add_tempo_point(const String &p_segment, double p_beat, double p_bpm, bool p_ramp) { return call_runtime("add_tempo_point", args(p_segment, p_beat, p_bpm, p_ramp)); }
void WaveGraphMusic::clear_tempo_points(const String &p_segment) { call_runtime("clear_tempo_points", args(p_segment)); }

bool WaveGraphMusic::add_stem(const String &p_segment, const String &p_name, const String &p_clip) { return call_runtime("add_stem", args(p_segment, p_name, p_clip)); }
void WaveGraphMusic::remove_stem(const String &p_segment, const String &p_name) { call_runtime("remove_stem", args(p_segment, p_name)); }
bool WaveGraphMusic::rename_stem(const String &p_segment, const String &p_old, const String &p_new) { return call_runtime("rename_stem", args(p_segment, p_old, p_new)); }
bool WaveGraphMusic::set_stem_property(const String &p_segment, const String &p_stem, const String &p_key, const Variant &p_value) { return call_runtime("set_stem_property", args(p_segment, p_stem, p_key, p_value)); }
Array WaveGraphMusic::get_stems(const String &p_segment) const { return call_runtime("get_stems", args(p_segment)); }

bool WaveGraphMusic::add_marker(const String &p_segment, const String &p_name, double p_beat) { return call_runtime("add_marker", args(p_segment, p_name, p_beat)); }
void WaveGraphMusic::remove_marker(const String &p_segment, const String &p_name) { call_runtime("remove_marker", args(p_segment, p_name)); }
bool WaveGraphMusic::rename_marker(const String &p_segment, const String &p_old, const String &p_new) { return call_runtime("rename_marker", args(p_segment, p_old, p_new)); }
bool WaveGraphMusic::set_marker_beat(const String &p_segment, const String &p_name, double p_beat) { return call_runtime("set_marker_beat", args(p_segment, p_name, p_beat)); }
Array WaveGraphMusic::get_markers(const String &p_segment) const { return call_runtime("get_markers", args(p_segment)); }

bool WaveGraphMusic::add_state(const String &p_name) { return call_runtime("add_state", args(p_name)); }
void WaveGraphMusic::remove_state(const String &p_name) { call_runtime("remove_state", args(p_name)); }
bool WaveGraphMusic::rename_state(const String &p_old, const String &p_new) { return call_runtime("rename_state", args(p_old, p_new)); }
bool WaveGraphMusic::has_state(const String &p_name) const { return call_runtime("has_state", args(p_name)); }
PackedStringArray WaveGraphMusic::get_state_names() const { return call_runtime("get_state_names"); }
Dictionary WaveGraphMusic::get_state_info(const String &p_name) const { return call_runtime("get_state_info", args(p_name)); }
bool WaveGraphMusic::set_state_property(const String &p_name, const String &p_key, const Variant &p_value) { return call_runtime("set_state_property", args(p_name, p_key, p_value)); }
bool WaveGraphMusic::add_to_playlist(const String &p_state, const String &p_segment, int32_t p_index) { return call_runtime("add_to_playlist", args(p_state, p_segment, p_index)); }
void WaveGraphMusic::remove_from_playlist(const String &p_state, int32_t p_index) { call_runtime("remove_from_playlist", args(p_state, p_index)); }

int32_t WaveGraphMusic::add_transition(const String &p_from, const String &p_to) { return call_runtime("add_transition", args(p_from, p_to)); }
void WaveGraphMusic::remove_transition(int32_t p_index) { call_runtime("remove_transition", args(p_index)); }
bool WaveGraphMusic::set_transition_property(int32_t p_index, const String &p_key, const Variant &p_value) { return call_runtime("set_transition_property", args(p_index, p_key, p_value)); }
Array WaveGraphMusic::get_transitions() const { return call_runtime("get_transitions"); }
Dictionary WaveGraphMusic::find_transition(const String &p_from, const String &p_to, const String &p_from_segment) const { return call_runtime("find_transition", args(p_from, p_to, p_from_segment)); }

bool WaveGraphMusic::add_stinger(const String &p_name, const String &p_clip) { return call_runtime("add_stinger", args(p_name, p_clip)); }
void WaveGraphMusic::remove_stinger(const String &p_name) { call_runtime("remove_stinger", args(p_name)); }
bool WaveGraphMusic::rename_stinger(const String &p_old, const String &p_new) { return call_runtime("rename_stinger", args(p_old, p_new)); }
bool WaveGraphMusic::set_stinger_property(const String &p_name, const String &p_key, const Variant &p_value) { return call_runtime("set_stinger_property", args(p_name, p_key, p_value)); }
Array WaveGraphMusic::get_stingers() const { return call_runtime("get_stingers"); }

bool WaveGraphMusic::add_parameter(const String &p_name, double p_default, double p_min, double p_max) { return call_runtime("add_parameter", args(p_name, p_default, p_min, p_max)); }
void WaveGraphMusic::remove_parameter(const String &p_name) { call_runtime("remove_parameter", args(p_name)); }
bool WaveGraphMusic::rename_parameter(const String &p_old, const String &p_new) { return call_runtime("rename_parameter", args(p_old, p_new)); }
bool WaveGraphMusic::set_parameter_property(const String &p_name, const String &p_key, const Variant &p_value) { return call_runtime("set_parameter_property", args(p_name, p_key, p_value)); }
Array WaveGraphMusic::get_parameters() const { return call_runtime("get_parameters"); }

bool WaveGraphMusic::compile() { return call_runtime("compile"); }
Array WaveGraphMusic::get_diagnostics() const { return call_runtime("get_diagnostics"); }
bool WaveGraphMusic::is_playable() const { return call_runtime("is_playable"); }
PackedStringArray WaveGraphMusic::get_clip_paths() const { return call_runtime("get_clip_paths"); }
String WaveGraphMusic::to_text() const { return call_runtime("to_text"); }
Error WaveGraphMusic::from_text(const String &p_text) { return wgb::to_error(int64_t(call_runtime("from_text", args(p_text)))); }
void WaveGraphMusic::set_document(const String &p_text) { call_runtime("set_document", args(p_text)); }
String WaveGraphMusic::get_document() const { return to_text(); }

void WaveGraphMusic::set_state(const String &p_state) {
	record_music("music_state", get_path(), String(), p_state);
	call_runtime("set_state", args(p_state));
}
String WaveGraphMusic::get_state() const { return call_runtime("get_state"); }
void WaveGraphMusic::play_stinger(const String &p_stinger) {
	record_music("stinger", get_path(), String(), p_stinger);
	call_runtime("play_stinger", args(p_stinger));
}
void WaveGraphMusic::set_parameter(const String &p_name, double p_value) {
	record_music("music_param", get_path(), p_name, p_value);
	call_runtime("set_parameter", args(p_name, p_value));
}
double WaveGraphMusic::get_parameter(const String &p_name) const { return call_runtime("get_parameter", args(p_name)); }
Dictionary WaveGraphMusic::get_position() const { return call_runtime("get_position"); }

void WaveGraphMusic::set_tempo(double p_bpm, double p_ramp_seconds) {
	ERR_FAIL_NULL(handle);
	record_tempo(get_path(), p_bpm, p_ramp_seconds);
	wgapi.wg_music_set_tempo(handle, p_bpm, p_ramp_seconds);
}
double WaveGraphMusic::get_tempo() const { return call_runtime("get_tempo"); }
bool WaveGraphMusic::set_tempo_mode(const String &p_mode) {
	ERR_FAIL_NULL_V(handle, false);
	const int32_t mode = p_mode == "clock" ? WG_MUSIC_TEMPO_CLOCK : p_mode == "resample" ? WG_MUSIC_TEMPO_RESAMPLE : -1;
	ERR_FAIL_COND_V_MSG(mode < 0, false, String("WaveGraphMusic.set_tempo_mode: \"clock\" or \"resample\", not \"") + p_mode + String("\"."));
	record_music("music_tempo_mode", get_path(), String(), p_mode);
	return wgapi.wg_music_set_tempo_mode(handle, mode) == WG_OK;
}
String WaveGraphMusic::get_tempo_mode() const { return call_runtime("get_tempo_mode"); }

// Beat, bar, marker, state, segment and stinger events of every playback
// since the last poll, emitted as signals (the event's "type" is the
// signal's name). Runs every frame while this music has playbacks.
Array WaveGraphMusic::poll() {
	const Array events = call_runtime("poll");
	for (int64_t i = 0; i < events.size(); i++) {
		const Dictionary d = events[i];
		const String type = d.get("type", "");
		if (type == "beat") {
			emit_signal("beat", d["bar"], d["beat"]);
		} else if (type == "bar") {
			emit_signal("bar", d["bar"]);
		} else if (type == "marker") {
			emit_signal("marker", d["name"], d["segment"]);
		} else if (type == "state_changed") {
			emit_signal("state_changed", d["from"], d["to"]);
		} else if (type == "segment_started") {
			emit_signal("segment_started", d["segment"], d["state"]);
		} else if (type == "stinger_played") {
			emit_signal("stinger_played", d["name"]);
		}
	}
	if (polling && int64_t(call_runtime("channel_count")) == 0) {
		SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
		const Callable cb = callable_mp(this, &WaveGraphMusic::_on_process_frame);
		if (tree && tree->is_connected("process_frame", cb)) {
			tree->disconnect("process_frame", cb);
		}
		polling = false;
	}
	return events;
}

void WaveGraphMusic::_on_process_frame() {
	poll();
}

void WaveGraphMusic::_start_polling() const {
	if (polling) {
		return;
	}
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	if (!tree) {
		return;
	}
	WaveGraphMusic *self = const_cast<WaveGraphMusic *>(this);
	const Callable cb = callable_mp(self, &WaveGraphMusic::_on_process_frame);
	if (!tree->is_connected("process_frame", cb)) {
		tree->connect("process_frame", cb);
	}
	polling = true;
}

Dictionary WaveGraphMusic::get_active_clock() {
	return wgb::runtime_call("music_active_clock");
}

PackedVector2Array WaveGraphMusic::render_music(int64_t p_frames, const Array &p_actions) {
	PackedVector2Array out;
	ERR_FAIL_NULL_V(handle, out);
	if (p_frames <= 0) {
		return out;
	}
	out.resize(p_frames);
	const std::string actions = wgb::encode(p_actions);
	const int64_t n = wgapi.wg_music_render(handle, p_frames, actions.c_str(), reinterpret_cast<float *>(out.ptrw()));
	out.resize(n);
	_start_polling(); // the render's events reach poll() and the signals
	return out;
}

Ref<AudioStreamPlayback> WaveGraphMusic::_instantiate_playback() const {
	Ref<WaveGraphMusicPlayback> pb;
	pb.instantiate();
	pb->stream = Ref<WaveGraphMusic>(const_cast<WaveGraphMusic *>(this));
	if (!handle) {
		return pb;
	}
	wgb::sync_mix_rate();
	const CharString path = get_path().utf8();
	wgapi.wg_music_set_path(handle, path.get_data());
	pb->voice = wgapi.wg_music_voice_create(handle);
	if (bool(pb->call_runtime("is_valid"))) {
		_start_polling();
	}
	return pb;
}

String WaveGraphMusic::_get_stream_name() const {
	return get_path().is_empty() ? String("WaveGraphMusic") : get_path().get_file();
}

double WaveGraphMusic::_get_length() const {
	return 0.0;
}

bool WaveGraphMusic::_is_monophonic() const {
	return true;
}

TypedArray<Dictionary> WaveGraphMusic::_get_parameter_list() const {
	TypedArray<Dictionary> list;
	if (!handle) {
		return list;
	}
	const Array params = call_runtime("get_parameter_list");
	for (int64_t i = 0; i < params.size(); i++) {
		const Dictionary p = params[i];
		Dictionary d;
		d["name"] = p["name"];
		d["usage"] = PROPERTY_USAGE_DEFAULT;
		d["type"] = Variant::FLOAT;
		d["hint"] = PROPERTY_HINT_RANGE;
		d["hint_string"] = String::num(double(p["min"])) + String(",") + String::num(double(p["max"])) + String(",0.001");
		d["default_value"] = double(p["default"]);
		list.push_back(d);
	}
	return list;
}

void WaveGraphMusic::_bind_methods() {
	ClassDB::bind_method(D_METHOD("play_midi", "midi", "instrument", "options"), &WaveGraphMusic::play_midi, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("stop_midi", "track"), &WaveGraphMusic::stop_midi, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("set_bpm", "bpm"), &WaveGraphMusic::set_bpm);
	ClassDB::bind_method(D_METHOD("get_bpm"), &WaveGraphMusic::get_bpm);
	ClassDB::bind_method(D_METHOD("set_beats_per_bar", "beats"), &WaveGraphMusic::set_beats_per_bar);
	ClassDB::bind_method(D_METHOD("get_beats_per_bar"), &WaveGraphMusic::get_beats_per_bar);
	ClassDB::bind_method(D_METHOD("set_beat_unit", "unit"), &WaveGraphMusic::set_beat_unit);
	ClassDB::bind_method(D_METHOD("get_beat_unit"), &WaveGraphMusic::get_beat_unit);
	ClassDB::bind_method(D_METHOD("set_initial_state", "state"), &WaveGraphMusic::set_initial_state);
	ClassDB::bind_method(D_METHOD("get_initial_state"), &WaveGraphMusic::get_initial_state);
	ClassDB::bind_method(D_METHOD("set_follow_group", "group"), &WaveGraphMusic::set_follow_group);
	ClassDB::bind_method(D_METHOD("get_follow_group"), &WaveGraphMusic::get_follow_group);
	ClassDB::bind_method(D_METHOD("set_follow_parameters", "follow"), &WaveGraphMusic::set_follow_parameters);
	ClassDB::bind_method(D_METHOD("get_follow_parameters"), &WaveGraphMusic::get_follow_parameters);
	ClassDB::bind_method(D_METHOD("set_random_seed", "seed"), &WaveGraphMusic::set_random_seed);
	ClassDB::bind_method(D_METHOD("get_random_seed"), &WaveGraphMusic::get_random_seed);

	ClassDB::bind_method(D_METHOD("add_segment", "name", "bars"), &WaveGraphMusic::add_segment, DEFVAL(4));
	ClassDB::bind_method(D_METHOD("remove_segment", "name"), &WaveGraphMusic::remove_segment);
	ClassDB::bind_method(D_METHOD("rename_segment", "old_name", "new_name"), &WaveGraphMusic::rename_segment);
	ClassDB::bind_method(D_METHOD("move_segment", "name", "index"), &WaveGraphMusic::move_segment);
	ClassDB::bind_method(D_METHOD("has_segment", "name"), &WaveGraphMusic::has_segment);
	ClassDB::bind_method(D_METHOD("get_segment_names"), &WaveGraphMusic::get_segment_names);
	ClassDB::bind_method(D_METHOD("get_segment", "name"), &WaveGraphMusic::get_segment);
	ClassDB::bind_method(D_METHOD("set_segment_property", "name", "key", "value"), &WaveGraphMusic::set_segment_property);
	ClassDB::bind_method(D_METHOD("get_segment_beat_times", "name"), &WaveGraphMusic::get_segment_beat_times);
	ClassDB::bind_method(D_METHOD("add_tempo_point", "segment", "beat", "bpm", "ramp"), &WaveGraphMusic::add_tempo_point, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("clear_tempo_points", "segment"), &WaveGraphMusic::clear_tempo_points);

	ClassDB::bind_method(D_METHOD("add_stem", "segment", "name", "clip"), &WaveGraphMusic::add_stem, DEFVAL(""));
	ClassDB::bind_method(D_METHOD("remove_stem", "segment", "name"), &WaveGraphMusic::remove_stem);
	ClassDB::bind_method(D_METHOD("rename_stem", "segment", "old_name", "new_name"), &WaveGraphMusic::rename_stem);
	ClassDB::bind_method(D_METHOD("set_stem_property", "segment", "stem", "key", "value"), &WaveGraphMusic::set_stem_property);
	ClassDB::bind_method(D_METHOD("get_stems", "segment"), &WaveGraphMusic::get_stems);

	ClassDB::bind_method(D_METHOD("add_marker", "segment", "name", "beat"), &WaveGraphMusic::add_marker);
	ClassDB::bind_method(D_METHOD("remove_marker", "segment", "name"), &WaveGraphMusic::remove_marker);
	ClassDB::bind_method(D_METHOD("rename_marker", "segment", "old_name", "new_name"), &WaveGraphMusic::rename_marker);
	ClassDB::bind_method(D_METHOD("set_marker_beat", "segment", "name", "beat"), &WaveGraphMusic::set_marker_beat);
	ClassDB::bind_method(D_METHOD("get_markers", "segment"), &WaveGraphMusic::get_markers);

	ClassDB::bind_method(D_METHOD("add_state", "name"), &WaveGraphMusic::add_state);
	ClassDB::bind_method(D_METHOD("remove_state", "name"), &WaveGraphMusic::remove_state);
	ClassDB::bind_method(D_METHOD("rename_state", "old_name", "new_name"), &WaveGraphMusic::rename_state);
	ClassDB::bind_method(D_METHOD("has_state", "name"), &WaveGraphMusic::has_state);
	ClassDB::bind_method(D_METHOD("get_state_names"), &WaveGraphMusic::get_state_names);
	ClassDB::bind_method(D_METHOD("get_state_info", "name"), &WaveGraphMusic::get_state_info);
	ClassDB::bind_method(D_METHOD("set_state_property", "name", "key", "value"), &WaveGraphMusic::set_state_property);
	ClassDB::bind_method(D_METHOD("add_to_playlist", "state", "segment", "index"), &WaveGraphMusic::add_to_playlist, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("remove_from_playlist", "state", "index"), &WaveGraphMusic::remove_from_playlist);

	ClassDB::bind_method(D_METHOD("add_transition", "from", "to"), &WaveGraphMusic::add_transition);
	ClassDB::bind_method(D_METHOD("remove_transition", "index"), &WaveGraphMusic::remove_transition);
	ClassDB::bind_method(D_METHOD("set_transition_property", "index", "key", "value"), &WaveGraphMusic::set_transition_property);
	ClassDB::bind_method(D_METHOD("get_transitions"), &WaveGraphMusic::get_transitions);
	ClassDB::bind_method(D_METHOD("find_transition", "from", "to", "from_segment"), &WaveGraphMusic::find_transition, DEFVAL(""));

	ClassDB::bind_method(D_METHOD("add_stinger", "name", "clip"), &WaveGraphMusic::add_stinger, DEFVAL(""));
	ClassDB::bind_method(D_METHOD("remove_stinger", "name"), &WaveGraphMusic::remove_stinger);
	ClassDB::bind_method(D_METHOD("rename_stinger", "old_name", "new_name"), &WaveGraphMusic::rename_stinger);
	ClassDB::bind_method(D_METHOD("set_stinger_property", "name", "key", "value"), &WaveGraphMusic::set_stinger_property);
	ClassDB::bind_method(D_METHOD("get_stingers"), &WaveGraphMusic::get_stingers);

	ClassDB::bind_method(D_METHOD("add_parameter", "name", "default", "min", "max"), &WaveGraphMusic::add_parameter, DEFVAL(0.0), DEFVAL(0.0), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("remove_parameter", "name"), &WaveGraphMusic::remove_parameter);
	ClassDB::bind_method(D_METHOD("rename_parameter", "old_name", "new_name"), &WaveGraphMusic::rename_parameter);
	ClassDB::bind_method(D_METHOD("set_parameter_property", "name", "key", "value"), &WaveGraphMusic::set_parameter_property);
	ClassDB::bind_method(D_METHOD("get_parameters"), &WaveGraphMusic::get_parameters);

	ClassDB::bind_method(D_METHOD("compile"), &WaveGraphMusic::compile);
	ClassDB::bind_method(D_METHOD("get_diagnostics"), &WaveGraphMusic::get_diagnostics);
	ClassDB::bind_method(D_METHOD("is_playable"), &WaveGraphMusic::is_playable);
	ClassDB::bind_method(D_METHOD("get_clip_paths"), &WaveGraphMusic::get_clip_paths);
	ClassDB::bind_method(D_METHOD("to_text"), &WaveGraphMusic::to_text);
	ClassDB::bind_method(D_METHOD("from_text", "text"), &WaveGraphMusic::from_text);

	ClassDB::bind_method(D_METHOD("set_state", "state"), &WaveGraphMusic::set_state);
	ClassDB::bind_method(D_METHOD("get_state"), &WaveGraphMusic::get_state);
	ClassDB::bind_method(D_METHOD("play_stinger", "stinger"), &WaveGraphMusic::play_stinger);
	ClassDB::bind_method(D_METHOD("set_parameter", "name", "value"), &WaveGraphMusic::set_parameter);
	ClassDB::bind_method(D_METHOD("get_parameter", "name"), &WaveGraphMusic::get_parameter);
	ClassDB::bind_method(D_METHOD("get_position"), &WaveGraphMusic::get_position);
	ClassDB::bind_method(D_METHOD("set_tempo", "bpm", "ramp_seconds"), &WaveGraphMusic::set_tempo, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("get_tempo"), &WaveGraphMusic::get_tempo);
	ClassDB::bind_method(D_METHOD("set_tempo_mode", "mode"), &WaveGraphMusic::set_tempo_mode);
	ClassDB::bind_method(D_METHOD("get_tempo_mode"), &WaveGraphMusic::get_tempo_mode);
	ClassDB::bind_method(D_METHOD("poll"), &WaveGraphMusic::poll);
	ClassDB::bind_method(D_METHOD("render_music", "frames", "actions"), &WaveGraphMusic::render_music, DEFVAL(Array()));
	ClassDB::bind_static_method("WaveGraphMusic", D_METHOD("get_active_clock"), &WaveGraphMusic::get_active_clock);

	ClassDB::bind_method(D_METHOD("set_document", "text"), &WaveGraphMusic::set_document);
	ClassDB::bind_method(D_METHOD("get_document"), &WaveGraphMusic::get_document);
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "document", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_document", "get_document");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bpm", PROPERTY_HINT_RANGE, "20,400,0.01"), "set_bpm", "get_bpm");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "beats_per_bar", PROPERTY_HINT_RANGE, "1,32,1"), "set_beats_per_bar", "get_beats_per_bar");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "beat_unit", PROPERTY_HINT_RANGE, "1,64,1"), "set_beat_unit", "get_beat_unit");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "initial_state"), "set_initial_state", "get_initial_state");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "follow_group"), "set_follow_group", "get_follow_group");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "follow_parameters"), "set_follow_parameters", "get_follow_parameters");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "random_seed"), "set_random_seed", "get_random_seed");

	ADD_SIGNAL(MethodInfo("music_changed"));
	ADD_SIGNAL(MethodInfo("beat", PropertyInfo(Variant::INT, "bar"), PropertyInfo(Variant::INT, "beat")));
	ADD_SIGNAL(MethodInfo("bar", PropertyInfo(Variant::INT, "bar")));
	ADD_SIGNAL(MethodInfo("marker", PropertyInfo(Variant::STRING, "name"), PropertyInfo(Variant::STRING, "segment")));
	ADD_SIGNAL(MethodInfo("state_changed", PropertyInfo(Variant::STRING, "from"), PropertyInfo(Variant::STRING, "to")));
	ADD_SIGNAL(MethodInfo("segment_started", PropertyInfo(Variant::STRING, "segment"), PropertyInfo(Variant::STRING, "state")));
	ADD_SIGNAL(MethodInfo("stinger_played", PropertyInfo(Variant::STRING, "name")));
}

// ---------------------------------------------------------------------------
// .wavemusic files (text stays text)

PackedStringArray ResourceFormatLoaderWaveGraphMusic::_get_recognized_extensions() const {
	PackedStringArray e;
	e.push_back("wavemusic");
	return e;
}

bool ResourceFormatLoaderWaveGraphMusic::_handles_type(const StringName &p_type) const {
	return p_type == StringName("WaveGraphMusic") || p_type == StringName("AudioStream") || p_type == StringName("Resource");
}

String ResourceFormatLoaderWaveGraphMusic::_get_resource_type(const String &p_path) const {
	return p_path.get_extension().to_lower() == "wavemusic" ? "WaveGraphMusic" : "";
}

PackedStringArray ResourceFormatLoaderWaveGraphMusic::_get_dependencies(const String &p_path, bool p_add_types) const {
	PackedStringArray deps;
	Ref<WaveGraphMusic> m;
	m.instantiate();
	if (m->from_text(FileAccess::get_file_as_string(p_path)) != OK) {
		return deps;
	}
	for (const String &p : m->get_clip_paths()) {
		// Only Godot resources: a sample referenced in place (an absolute path) isn't
		// one; the export plugin packs it instead.
		if (!p.begins_with("res://") && !p.begins_with("uid://")) {
			continue;
		}
		deps.push_back(p_add_types ? p + String("::AudioStream") : p);
	}
	return deps;
}

Variant ResourceFormatLoaderWaveGraphMusic::_load(const String &p_path, const String &p_original_path, bool p_use_sub_threads, int32_t p_cache_mode) const {
	if (!FileAccess::file_exists(p_path)) {
		return ERR_FILE_NOT_FOUND;
	}
	Ref<WaveGraphMusic> m;
	m.instantiate();
	const Error err = m->from_text(FileAccess::get_file_as_string(p_path));
	if (err != OK) {
		return err;
	}
	return m;
}

Error ResourceFormatSaverWaveGraphMusic::_save(const Ref<Resource> &p_resource, const String &p_path, uint32_t p_flags) {
	Ref<WaveGraphMusic> m = p_resource;
	if (m.is_null()) {
		return ERR_INVALID_PARAMETER;
	}
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::WRITE);
	if (f.is_null()) {
		return ERR_CANT_OPEN;
	}
	f->store_string(m->to_text());
	return OK;
}

bool ResourceFormatSaverWaveGraphMusic::_recognize(const Ref<Resource> &p_resource) const {
	return Object::cast_to<WaveGraphMusic>(p_resource.ptr()) != nullptr;
}

PackedStringArray ResourceFormatSaverWaveGraphMusic::_get_recognized_extensions(const Ref<Resource> &p_resource) const {
	PackedStringArray e;
	if (Object::cast_to<WaveGraphMusic>(p_resource.ptr())) {
		e.push_back("wavemusic");
	}
	return e;
}
