// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — WaveGraphReference: the fixed reference graph
// (footsteps: weighted clip pick, pitch offset, speed gain, delay) that tests
// compare node graphs against. Its DSP runs in the WaveGraph runtime; this
// class holds the clips as Godot resources and decodes them for it.

#pragma once

#include "runtime_api.h"

#include <godot_cpp/classes/audio_frame.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <array>

namespace godot {

class WaveGraphReference;

class WaveGraphReferencePlayback : public AudioStreamPlayback {
	GDCLASS(WaveGraphReferencePlayback, AudioStreamPlayback)

	friend class WaveGraphReference;

	Ref<WaveGraphReference> stream;
	wg_reference_voice *voice = nullptr;

protected:
	static void _bind_methods() {}

public:
	~WaveGraphReferencePlayback();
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

class WaveGraphReference : public AudioStream {
	GDCLASS(WaveGraphReference, AudioStream)

	friend class WaveGraphReferencePlayback;

public:
	static constexpr int SURFACE_COUNT = 2;

private:
	wg_reference *handle = nullptr;
	std::array<TypedArray<AudioStream>, SURFACE_COUNT> surface_clips;
	std::array<PackedFloat32Array, SURFACE_COUNT> surface_weights;
	mutable double prepared_rate = 0.0;
	mutable bool prepared_dirty = true;

	void _ensure_prepared() const;
	Variant _call(const char *p_method, const Array &p_args = Array()) const;

protected:
	static void _bind_methods();

public:
	WaveGraphReference();
	~WaveGraphReference();

	void set_length_seconds(double p_seconds);
	double get_length_seconds() const;
	void set_speed_smoothing_ms(double p_ms);
	double get_speed_smoothing_ms() const;
	void set_surface_0_clips(const TypedArray<AudioStream> &p_clips);
	TypedArray<AudioStream> get_surface_0_clips() const;
	void set_surface_1_clips(const TypedArray<AudioStream> &p_clips);
	TypedArray<AudioStream> get_surface_1_clips() const;
	void set_surface_0_weights(const PackedFloat32Array &p_weights);
	PackedFloat32Array get_surface_0_weights() const;
	void set_surface_1_weights(const PackedFloat32Array &p_weights);
	PackedFloat32Array get_surface_1_weights() const;
	void set_no_repeat(int32_t p_count);
	int32_t get_no_repeat() const;
	void set_pitch_variation(double p_semitones);
	double get_pitch_variation() const;
	void set_random_seed(int64_t p_seed);
	int64_t get_random_seed() const;
	void set_start_delay_ms(double p_ms);
	double get_start_delay_ms() const;
	void set_delay_ms(double p_ms);
	double get_delay_ms() const;
	void set_delay_mix(double p_mix);
	double get_delay_mix() const;
	void reset_random();
	PackedInt32Array simulate_picks(int p_surface, int p_count) const;
	bool prepare();
	PackedStringArray get_prepare_errors() const;
	int64_t get_prepared_frames(int p_surface, int p_index) const;
	int64_t get_frames_mixed() const;
	Array get_voice_trace() const;
	PackedVector2Array render_voice(const Dictionary &p_inputs, int64_t p_max_frames, const Array &p_changes = Array());
	void clear_voice_trace();
	static Dictionary get_mix_stats();
	static void reset_mix_stats();
	static void set_audit_force_allocation(bool p_enabled);

	Ref<AudioStreamPlayback> _instantiate_playback() const override;
	String _get_stream_name() const override;
	double _get_length() const override;
	bool _is_monophonic() const override;
	TypedArray<Dictionary> _get_parameter_list() const override;
};

} // namespace godot
