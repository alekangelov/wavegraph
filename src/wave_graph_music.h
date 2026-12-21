// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — interactive music (WaveGraphMusic, an AudioStream)
// and its playback. The music document, compiler and engine live in the
// WaveGraph runtime; these classes keep Godot's API and signals.

#pragma once

#include "runtime_api.h"

#include <godot_cpp/classes/audio_frame.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/classes/resource_format_loader.hpp>
#include <godot_cpp/classes/resource_format_saver.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace godot {

class WaveGraph;
class WaveGraphMusic;

class WaveGraphMusicPlayback : public AudioStreamPlayback {
	GDCLASS(WaveGraphMusicPlayback, AudioStreamPlayback)

	friend class WaveGraphMusic;

	Ref<WaveGraphMusic> stream;
	wg_music_voice *voice = nullptr;
	Variant call_runtime(const char *p_method, const Array &p_args = Array()) const;

protected:
	static void _bind_methods();

public:
	~WaveGraphMusicPlayback();

	void set_state(const String &p_state);
	String get_state() const;
	void play_stinger(const String &p_stinger);
	Dictionary get_position() const;
	// Runtime tempo of this playback only (wg_music_voice_set_tempo).
	void set_tempo(double p_bpm, double p_ramp_seconds = 0.0);

	void _start(double p_from_pos) override;
	void _stop() override;
	bool _is_playing() const override;
	int32_t _get_loop_count() const override;
	double _get_playback_position() const override;
	void _seek(double p_position) override;
	int32_t _mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) override;
	void _set_parameter(const StringName &p_name, const Variant &p_value) override;
	Variant _get_parameter(const StringName &p_name) const override;
};

class WaveGraphMusic : public AudioStream {
	GDCLASS(WaveGraphMusic, AudioStream)

	friend class WaveGraphMusicPlayback;

	wg_music *handle = nullptr;
	mutable bool polling = false;

	void _start_polling() const;
	void _on_process_frame();

protected:
	static void _bind_methods();

public:
	WaveGraphMusic();
	~WaveGraphMusic();

	Variant call_runtime(const char *p_method, const Array &p_args = Array()) const;

	void set_bpm(double p_bpm);
	double get_bpm() const;
	void set_beats_per_bar(int32_t p_beats);
	int32_t get_beats_per_bar() const;
	void set_beat_unit(int32_t p_unit);
	int32_t get_beat_unit() const;
	void set_initial_state(const String &p_state);
	String get_initial_state() const;
	void set_random_seed(int64_t p_seed);
	int64_t get_random_seed() const;

	bool add_segment(const String &p_name, int32_t p_bars);
	void remove_segment(const String &p_name);
	bool rename_segment(const String &p_old, const String &p_new);
	bool move_segment(const String &p_name, int32_t p_index);
	bool has_segment(const String &p_name) const;
	PackedStringArray get_segment_names() const;
	Dictionary get_segment(const String &p_name) const;
	bool set_segment_property(const String &p_name, const String &p_key, const Variant &p_value);
	PackedFloat64Array get_segment_beat_times(const String &p_name) const;
	bool add_tempo_point(const String &p_segment, double p_beat, double p_bpm, bool p_ramp);
	void clear_tempo_points(const String &p_segment);

	bool add_stem(const String &p_segment, const String &p_name, const String &p_clip);
	void remove_stem(const String &p_segment, const String &p_name);
	bool rename_stem(const String &p_segment, const String &p_old, const String &p_new);
	bool set_stem_property(const String &p_segment, const String &p_stem, const String &p_key, const Variant &p_value);
	Array get_stems(const String &p_segment) const;

	bool add_marker(const String &p_segment, const String &p_name, double p_beat);
	void remove_marker(const String &p_segment, const String &p_name);
	bool rename_marker(const String &p_segment, const String &p_old, const String &p_new);
	bool set_marker_beat(const String &p_segment, const String &p_name, double p_beat);
	Array get_markers(const String &p_segment) const;

	bool add_state(const String &p_name);
	void remove_state(const String &p_name);
	bool rename_state(const String &p_old, const String &p_new);
	bool has_state(const String &p_name) const;
	PackedStringArray get_state_names() const;
	Dictionary get_state_info(const String &p_name) const;
	bool set_state_property(const String &p_name, const String &p_key, const Variant &p_value);
	bool add_to_playlist(const String &p_state, const String &p_segment, int32_t p_index);
	void remove_from_playlist(const String &p_state, int32_t p_index);

	int32_t add_transition(const String &p_from, const String &p_to);
	void remove_transition(int32_t p_index);
	bool set_transition_property(int32_t p_index, const String &p_key, const Variant &p_value);
	Array get_transitions() const;
	Dictionary find_transition(const String &p_from, const String &p_to, const String &p_from_segment) const;

	bool add_stinger(const String &p_name, const String &p_clip);
	void remove_stinger(const String &p_name);
	bool rename_stinger(const String &p_old, const String &p_new);
	bool set_stinger_property(const String &p_name, const String &p_key, const Variant &p_value);
	Array get_stingers() const;

	bool add_parameter(const String &p_name, double p_default, double p_min, double p_max);
	void remove_parameter(const String &p_name);
	bool rename_parameter(const String &p_old, const String &p_new);
	bool set_parameter_property(const String &p_name, const String &p_key, const Variant &p_value);
	Array get_parameters() const;

	// MIDI tracks played in time with the music (wave_graph_midi.cpp).
	int32_t play_midi(const Variant &p_midi, const Ref<WaveGraph> &p_instrument, const Dictionary &p_options = Dictionary());
	bool stop_midi(int32_t p_track = -1);

	bool compile();
	Array get_diagnostics() const;
	bool is_playable() const;
	PackedStringArray get_clip_paths() const;
	String to_text() const;
	Error from_text(const String &p_text);
	void set_document(const String &p_text);
	String get_document() const;

	void set_state(const String &p_state);
	String get_state() const;
	void play_stinger(const String &p_stinger);
	void set_parameter(const String &p_name, double p_value);
	double get_parameter(const String &p_name) const;
	Dictionary get_position() const;
	Array poll();
	// Tempo from gameplay (core docs/music.md "Tempo from gameplay"): runs the
	// music clock at p_bpm (0: the authored tempo maps), ramping over
	// p_ramp_seconds; every playback, and the start tempo of later ones.
	void set_tempo(double p_bpm, double p_ramp_seconds = 0.0);
	double get_tempo() const;
	// "clock" (clips keep their speed and pitch) or "resample" (clips follow, pitch moves).
	bool set_tempo_mode(const String &p_mode);
	String get_tempo_mode() const;
	// Global states (WaveGraphStates): the state group this music follows (its
	// states play the music states of the same name) and whether its layer
	// parameters follow the global parameters of the same name.
	void set_follow_group(const String &p_group);
	String get_follow_group() const;
	void set_follow_parameters(bool p_follow);
	bool get_follow_parameters() const;
	PackedVector2Array render_music(int64_t p_frames, const Array &p_actions);
	static Dictionary get_active_clock();

	Ref<AudioStreamPlayback> _instantiate_playback() const override;
	String _get_stream_name() const override;
	double _get_length() const override;
	bool _is_monophonic() const override;
	TypedArray<Dictionary> _get_parameter_list() const override;
};

class ResourceFormatLoaderWaveGraphMusic : public ResourceFormatLoader {
	GDCLASS(ResourceFormatLoaderWaveGraphMusic, ResourceFormatLoader)

protected:
	static void _bind_methods() {}

public:
	PackedStringArray _get_recognized_extensions() const override;
	bool _handles_type(const StringName &p_type) const override;
	String _get_resource_type(const String &p_path) const override;
	PackedStringArray _get_dependencies(const String &p_path, bool p_add_types) const override;
	Variant _load(const String &p_path, const String &p_original_path, bool p_use_sub_threads, int32_t p_cache_mode) const override;
};

class ResourceFormatSaverWaveGraphMusic : public ResourceFormatSaver {
	GDCLASS(ResourceFormatSaverWaveGraphMusic, ResourceFormatSaver)

protected:
	static void _bind_methods() {}

public:
	Error _save(const Ref<Resource> &p_resource, const String &p_path, uint32_t p_flags) override;
	bool _recognize(const Ref<Resource> &p_resource) const override;
	PackedStringArray _get_recognized_extensions(const Ref<Resource> &p_resource) const override;
};

} // namespace godot
