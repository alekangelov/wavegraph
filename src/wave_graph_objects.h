// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — object audio, binaural and ambisonics.
//
// - WaveGraphBinaural (an AudioStream): plays a WaveGraph through the
//   runtime's HRTF renderer (headphones, every platform) at an azimuth,
//   elevation and distance. Stereo into Godot's mix.
// - WaveGraphAmbisonic (an AudioStream): plays an AmbiX recording (4, 9 or
//   16 channels), turned with the listener (set_listener) and decoded to
//   binaural or to stereo speakers.
// - WaveGraphObjectOutput (a Node): the opt-in object output. The runtime
//   opens the platform's object renderer itself (Windows spatial audio:
//   Windows Sonic for Headphones, or Dolby Atmos for Headphones / Home
//   Theater and DTS when the user installed them) and plays the graphs
//   given to play() there, as objects that follow their nodes. Everything
//   else stays in Godot's mix. The null device does the same without
//   hardware (tests, ADM capture).

#pragma once

#include "runtime_api.h"
#include "wave_graph.h"

#include <godot_cpp/classes/audio_frame.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/basis.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <vector>

namespace godot {

class WaveGraphBinaural;

class WaveGraphBinauralPlayback : public AudioStreamPlayback {
	GDCLASS(WaveGraphBinauralPlayback, AudioStreamPlayback)

	friend class WaveGraphBinaural;

	Ref<WaveGraphBinaural> stream;
	Ref<WaveGraph> graph;
	wg_voice *voice = nullptr;
	wg_binaural *binaural = nullptr;

protected:
	static void _bind_methods() {}

public:
	~WaveGraphBinauralPlayback();
	void _start(double p_from_pos) override;
	void _stop() override;
	bool _is_playing() const override;
	double _get_playback_position() const override;
	int32_t _mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) override;
	void _set_parameter(const StringName &p_name, const Variant &p_value) override;
	Variant _get_parameter(const StringName &p_name) const override;
};

class WaveGraphBinaural : public AudioStream {
	GDCLASS(WaveGraphBinaural, AudioStream)

	friend class WaveGraphBinauralPlayback;

	Ref<WaveGraph> graph;
	std::atomic<float> azimuth{ 0.0f };
	std::atomic<float> elevation{ 0.0f };
	std::atomic<float> distance{ 0.0f };
	std::atomic<float> spread{ 0.0f };
	std::atomic<float> width{ 0.0f };
	std::atomic<float> air{ 1.0f };

protected:
	static void _bind_methods();

public:
	void set_graph(const Ref<WaveGraph> &p_graph);
	Ref<WaveGraph> get_graph() const;
	void set_azimuth(float p_degrees);
	float get_azimuth() const;
	void set_elevation(float p_degrees);
	float get_elevation() const;
	void set_distance(float p_metres);
	float get_distance() const;
	void set_spread(float p_spread);
	float get_spread() const;
	void set_width(float p_degrees);
	float get_width() const;
	void set_air(float p_air);
	float get_air() const;
	// Azimuth, elevation and distance of a world position as heard by a
	// listener (its global transform; Godot's -z forward).
	void set_from_positions(const Transform3D &p_listener, const Vector3 &p_source);

	wg_binaural_params params() const;
	// Offline: renders a graph binaurally (stereo, interleaved) for tests.
	static PackedFloat32Array render(const Ref<WaveGraph> &p_graph, float p_azimuth, float p_elevation, float p_distance, int32_t p_frames);
	static Dictionary hrtf_info();

	Ref<AudioStreamPlayback> _instantiate_playback() const override;
	String _get_stream_name() const override;
	double _get_length() const override;
	bool _is_monophonic() const override;
	TypedArray<Dictionary> _get_parameter_list() const override;
};

class WaveGraphAmbisonic;

class WaveGraphAmbisonicPlayback : public AudioStreamPlayback {
	GDCLASS(WaveGraphAmbisonicPlayback, AudioStreamPlayback)

	friend class WaveGraphAmbisonic;

	Ref<WaveGraphAmbisonic> stream;
	wg_ambi_bed *bed = nullptr;
	std::atomic<bool> playing{ false };
	std::atomic<int64_t> frames_played{ 0 };
	double rate = 48000.0;

protected:
	static void _bind_methods() {}

public:
	~WaveGraphAmbisonicPlayback();
	void _start(double p_from_pos) override;
	void _stop() override;
	bool _is_playing() const override;
	double _get_playback_position() const override;
	int32_t _mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) override;
};

class WaveGraphAmbisonic : public AudioStream {
	GDCLASS(WaveGraphAmbisonic, AudioStream)

	friend class WaveGraphAmbisonicPlayback;

	String file;
	wg_ambi_clip *clip = nullptr;
	double clip_rate = 0.0;
	String load_error;
	int32_t output = 0; // 0 binaural, 1 stereo speakers
	bool loop = true;
	float gain = 1.0f;
	Basis listener;
	mutable std::mutex playbacks_mutex; // main thread only (registration, rotation)
	mutable std::set<WaveGraphAmbisonicPlayback *> playbacks;

	void reload();

protected:
	static void _bind_methods();

public:
	enum Output {
		OUTPUT_BINAURAL = 0,
		OUTPUT_STEREO = 1,
	};

	~WaveGraphAmbisonic();
	void set_file(const String &p_path);
	String get_file() const;
	void set_output(Output p_output);
	Output get_output() const;
	void set_loop(bool p_loop);
	bool get_loop() const;
	void set_gain(float p_gain);
	float get_gain() const;
	int32_t get_order() const;
	double get_clip_length() const;
	String get_load_error() const;
	// The listener's orientation (a Camera3D's global basis). Playing
	// instances turn the field with a short ramp.
	void set_listener(const Basis &p_basis);
	Basis get_listener() const;
	void set_rotation_degrees(float p_yaw, float p_pitch, float p_roll);
	// Offline render for tests: stereo interleaved.
	PackedFloat32Array render(int32_t p_frames);

	void unregister_playback(WaveGraphAmbisonicPlayback *p_playback) const;

	Ref<AudioStreamPlayback> _instantiate_playback() const override;
	String _get_stream_name() const override;
	double _get_length() const override;
	bool _is_monophonic() const override;
};

class WaveGraphObjectOutput : public Node {
	GDCLASS(WaveGraphObjectOutput, Node)

public:
	enum Device {
		DEVICE_NULL = WG_DEVICE_NULL,
		DEVICE_WINDOWS_SPATIAL = WG_DEVICE_WINDOWS_SPATIAL,
	};

private:
	struct Sound {
		int32_t id = 0;
		Ref<WaveGraph> graph;
		wg_voice *voice = nullptr;
		ObjectID node;
		bool follow = false;
		bool removing = false;
		wg_object_params params = {};
	};

	Device device = DEVICE_WINDOWS_SPATIAL;
	int32_t bed_layout = WG_LAYOUT_7_1_4;
	int32_t max_objects = 32;
	double capture_seconds = 0.0;
	bool null_realtime = true;
	int32_t null_objects = 16;
	wg_scene *scene = nullptr;
	wg_object_output *output = nullptr;
	std::map<int32_t, Sound> sounds;
	NodePath listener_path;
	String last_error;

	Transform3D listener_transform() const;
	void update_positions();
	void collect();

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	~WaveGraphObjectOutput();

	void set_device(Device p_device);
	Device get_device() const;
	void set_bed_layout(int32_t p_layout);
	int32_t get_bed_layout() const;
	void set_max_objects(int32_t p_count);
	int32_t get_max_objects() const;
	void set_capture_seconds(double p_seconds);
	double get_capture_seconds() const;
	void set_null_realtime(bool p_realtime);
	bool get_null_realtime() const;
	void set_null_objects(int32_t p_count);
	int32_t get_null_objects() const;
	void set_listener_path(const NodePath &p_path);
	NodePath get_listener_path() const;

	Error open();
	void close();
	bool is_open() const;
	String get_last_error() const;
	// Plays a graph as an object. node: a Node3D it follows (or null: place
	// it with set_object). params: gain, spread, priority, distance, and
	// azimuth/elevation when there is no node. Returns its id (0: failed).
	int32_t play(const Ref<WaveGraph> &p_graph, Node3D *p_node, const Dictionary &p_params);
	void stop(int32_t p_id);
	void stop_all();
	void set_object(int32_t p_id, const Dictionary &p_params);
	bool is_object(int32_t p_id) const;
	bool is_playing(int32_t p_id) const;
	void set_parameter(int32_t p_id, const StringName &p_name, const Variant &p_value);
	Dictionary get_info() const;
	Dictionary get_stats() const;
	// Null device with capture_seconds: writes what it captured as ADM BWF.
	Dictionary export_adm(const String &p_path) const;
	static Dictionary probe(Device p_device);
	static Dictionary inspect_adm(const String &p_path);
};

} // namespace godot

VARIANT_ENUM_CAST(WaveGraphAmbisonic::Output);
VARIANT_ENUM_CAST(WaveGraphObjectOutput::Device);
