// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — multichannel output through Godot's speaker modes.
//
// Godot streams hand the mixer stereo frames, so a WaveGraph that should
// play in 5.1 or 7.1 goes through two pieces:
// - WaveGraphSurround (an AudioStream): plays a WaveGraph and renders it into
//   Godot's speaker layout with the runtime's multichannel mix (wg.h
//   wg_voice_mix_multi: a bed, or VBAP at an azimuth/elevation). It returns
//   the front pair to its player and leaves the other channel pairs in a
//   feed for the same mix step.
// - AudioEffectWaveGraphSurround (on the player's bus): writes the feed's
//   channel pairs (C/LFE, rears, sides) into the bus's matching channels.
// The player uses mix_target SURROUND on a bus of its own. In a stereo
// speaker mode the stream plays the ITU downmix (or the stereo pan) and the
// effect passes the bus through.

#pragma once

#include "runtime_api.h"
#include "wave_graph.h"

#include <godot_cpp/classes/audio_effect.hpp>
#include <godot_cpp/classes/audio_effect_instance.hpp>
#include <godot_cpp/classes/audio_frame.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>

#include <atomic>

namespace godot {

class WaveGraphSurround;

class WaveGraphSurroundPlayback : public AudioStreamPlayback {
	GDCLASS(WaveGraphSurroundPlayback, AudioStreamPlayback)

	friend class WaveGraphSurround;

	Ref<WaveGraphSurround> stream;
	Ref<WaveGraph> graph; // keeps the graph alive while the voice plays
	wg_voice *voice = nullptr;
	wg_pan_state pan_state = {};
	int32_t layout = WG_LAYOUT_STEREO;

protected:
	static void _bind_methods() {}

public:
	~WaveGraphSurroundPlayback();
	int32_t get_layout() const { return layout; }

	void _start(double p_from_pos) override;
	void _stop() override;
	bool _is_playing() const override;
	double _get_playback_position() const override;
	int32_t _mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) override;
	void _set_parameter(const StringName &p_name, const Variant &p_value) override;
	Variant _get_parameter(const StringName &p_name) const override;
};

class WaveGraphSurround : public AudioStream {
	GDCLASS(WaveGraphSurround, AudioStream)

	friend class WaveGraphSurroundPlayback;

	Ref<WaveGraph> graph;
	std::atomic<int32_t> pan_mode{ WG_PAN_BED };
	std::atomic<float> azimuth{ 0.0f };
	std::atomic<float> elevation{ 0.0f };
	std::atomic<float> width{ 60.0f };
	std::atomic<float> spread{ 0.0f };
	std::atomic<float> lfe{ 0.0f };
	int32_t feed = 0;
	int32_t force_layout = -1;

protected:
	static void _bind_methods();

public:
	enum PanMode {
		PAN_BED = WG_PAN_BED,
		PAN_POSITION = WG_PAN_POSITION,
	};

	void set_graph(const Ref<WaveGraph> &p_graph);
	Ref<WaveGraph> get_graph() const;
	void set_pan_mode(PanMode p_mode);
	PanMode get_pan_mode() const;
	void set_azimuth(float p_degrees);
	float get_azimuth() const;
	void set_elevation(float p_degrees);
	float get_elevation() const;
	void set_width(float p_degrees);
	float get_width() const;
	void set_spread(float p_spread);
	float get_spread() const;
	void set_lfe(float p_send);
	float get_lfe() const;
	void set_feed(int32_t p_feed);
	int32_t get_feed() const;
	void set_force_layout(int32_t p_layout);
	int32_t get_force_layout() const;

	wg_pan pan() const;
	// The layout Godot's speaker mode asks for (3.1 plays as stereo).
	static int32_t output_layout();
	// Test hook: plays the graph through a forced layout and runs the
	// effect's channel pairs on it; compares with wg_voice_mix_multi.
	static Dictionary selftest(const Ref<WaveGraph> &p_graph, int32_t p_layout, int32_t p_frames);

	Ref<AudioStreamPlayback> _instantiate_playback() const override;
	String _get_stream_name() const override;
	double _get_length() const override;
	bool _is_monophonic() const override;
	TypedArray<Dictionary> _get_parameter_list() const override;
};

class AudioEffectWaveGraphSurround;

class AudioEffectWaveGraphSurroundInstance : public AudioEffectInstance {
	GDCLASS(AudioEffectWaveGraphSurroundInstance, AudioEffectInstance)

	friend class AudioEffectWaveGraphSurround;

	int32_t feed = 0;
	int32_t pair = 0; // which of the bus's channel pairs this instance runs on
	int32_t pairs = 1;

protected:
	static void _bind_methods() {}

public:
	int32_t get_pair() const { return pair; }
	void _process(const void *p_src_buffer, AudioFrame *r_dst_buffer, int32_t p_frame_count) override;
	bool _process_silence() const override { return true; }
};

class AudioEffectWaveGraphSurround : public AudioEffect {
	GDCLASS(AudioEffectWaveGraphSurround, AudioEffect)

	int32_t feed = 0;
	int32_t channel_pairs = 0; // 0: from Godot's speaker mode
	uint32_t next = 0;

protected:
	static void _bind_methods();

public:
	void set_feed(int32_t p_feed);
	int32_t get_feed() const;
	void set_channel_pairs(int32_t p_pairs);
	int32_t get_channel_pairs() const;

	Ref<AudioEffectInstance> _instantiate() override;
};

} // namespace godot

VARIANT_ENUM_CAST(WaveGraphSurround::PanMode);
