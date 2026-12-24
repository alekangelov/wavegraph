// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — WaveGraphServer: sounds posted on game objects.
//
//   var h := WaveGraphServer.post(preload("res://sfx/gun.wavegraph"), $Enemy)
//   WaveGraphServer.set_parameter($Enemy, "speed", 3.0) # every sound on it
//   WaveGraphServer.fire(h, "shot")
//   WaveGraphServer.stop_all($Enemy, 0.2)
//
// Any Node3D or Node2D (or none, for a sound without a position) can carry
// sounds. No AudioStreamPlayer per sound: every voice goes into a runtime
// voice mixer (wg.h "Voice mixers"), one per Godot bus, and each mixer plays
// through one AudioStreamPlayer on that bus. Once per frame the server reads
// every object's position, works out its velocity, and hands the whole batch
// to the runtime, which sets each voice's _wg_* spatial inputs, attenuation,
// pan and audibility. Voices go through the category registry (limits,
// stealing, virtual voices) like players' voices. When an object leaves the
// tree its sounds stop. Guide: README.md "Sounds on game objects".

#pragma once

#include "runtime_api.h"
#include "wave_graph.h"

#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <deque>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

namespace godot {

// A bus's voice mixer, shared by the server and the output player's stream
// and playback: the audio server may still hold a playback for a moment
// after its player is gone, so the mixer goes with the last of them.
struct WaveGraphVoiceMixerRef {
	wg_voice_mixer *mixer = nullptr;
	explicit WaveGraphVoiceMixerRef(wg_voice_mixer *p_mixer) :
			mixer(p_mixer) {}
	~WaveGraphVoiceMixerRef();
	WaveGraphVoiceMixerRef(const WaveGraphVoiceMixerRef &) = delete;
	WaveGraphVoiceMixerRef &operator=(const WaveGraphVoiceMixerRef &) = delete;
};
using WaveGraphVoiceMixerPtr = std::shared_ptr<WaveGraphVoiceMixerRef>;

// The stream a bus's output player plays: the bus's voice mixer.
class WaveGraphServerPlayback : public AudioStreamPlayback {
	GDCLASS(WaveGraphServerPlayback, AudioStreamPlayback)

	friend class WaveGraphServerStream;
	WaveGraphVoiceMixerPtr mixer;
	bool active = false;

protected:
	static void _bind_methods() {}

public:
	void _start(double p_from_pos) override { active = true; }
	void _stop() override { active = false; }
	bool _is_playing() const override { return active; }
	int32_t _get_loop_count() const override { return 0; }
	double _get_playback_position() const override { return 0.0; }
	void _seek(double p_position) override {}
	int32_t _mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) override;
};

class WaveGraphServerStream : public AudioStream {
	GDCLASS(WaveGraphServerStream, AudioStream)

	friend class WaveGraphServer;
	WaveGraphVoiceMixerPtr mixer;

protected:
	static void _bind_methods() {}

public:
	Ref<AudioStreamPlayback> _instantiate_playback() const override;
	String _get_stream_name() const override { return "WaveGraphServer"; }
	double _get_length() const override { return 0.0; }
	bool _is_monophonic() const override { return true; }
};

class WaveGraphServer : public Object {
	GDCLASS(WaveGraphServer, Object)

	static WaveGraphServer *singleton;

	enum Kind {
		KIND_NONE = 0, // no position (a global sound, or a node that isn't 2D/3D)
		KIND_3D = 1,
		KIND_2D = 2,
	};

	struct Settings {
		float volume = 1.0f; // linear
		int32_t attenuation = WG_ATTENUATION_INVERSE;
		float unit_size = 10.0f;
		float max_distance = 0.0f;
		float exponent = 1.0f;
		float max_gain = 1.4125375f; // 3 dB, like AudioStreamPlayer3D
		float panning = 1.0f;
		float occlusion = 0.0f;
		int32_t room = 0;
	};

	float occlusion_db = 18.0f; // wg_voice_mixer_set_occlusion_db for every bus mixer
	// wg_voice_mixer_set_threads for every bus mixer (1: Godot's audio thread
	// alone). Read from wavegraph/mixing/voice_threads when the first bus
	// mixer is made, unless set_voice_threads came first.
	int32_t voice_threads = 1;
	bool voice_threads_set = false;

	struct ObjectRec {
		uint64_t id = 0;
		Kind kind = KIND_NONE;
		String label; // the node's path when it was first used
		Vector3 position;
		Vector3 velocity;
		bool has_position = false;
		Settings settings;
		Dictionary params; // per-object parameters: every sound on the object
		std::vector<int64_t> handles;
	};

	struct Emission {
		int64_t handle = 0;
		uint64_t object = 0; // 0: none
		int32_t bus = 0;
		int32_t slot = -1;
		wg_voice *voice = nullptr; // owned by the bus's mixer
		Ref<WaveGraph> graph;
		String path;
		int64_t trace_id = -1;
		bool stopping = false;
	};

	struct BusOut {
		String bus;
		wg_voice_mixer *mixer = nullptr; // held by ref
		WaveGraphVoiceMixerPtr ref;
		uint64_t player = 0; // the AudioStreamPlayer's instance id
		std::vector<int64_t> slot_handles;
		std::vector<wg_emitter> batch; // 3D objects and objects without a position
		std::vector<wg_emitter> batch_2d;
	};

	std::unordered_map<int64_t, Emission> emissions;
	std::unordered_map<uint64_t, ObjectRec> objects;
	std::vector<std::unique_ptr<BusOut>> buses;
	std::map<String, String> category_buses;
	bool category_buses_loaded = false;
	std::map<String, Ref<WaveGraph>> graph_cache;
	int64_t next_handle = 1;
	uint64_t output_node = 0; // parent of the bus players
	bool output_enabled = true;
	bool hooked = false;
	bool auto_update = true;
	uint64_t last_ticks_usec = 0;
	uint64_t listener_override = 0;
	String default_bus = "Master";
	float pixels_per_meter = 100.0f; // 2D: like WaveGraphEmitter2D
	Settings defaults_3d;
	Settings defaults_2d;
	wg_listener listener_3d = {};
	wg_listener listener_2d = {};
	Vector3 prev_listener_3d;
	Vector3 prev_listener_2d;
	bool has_prev_listener = false;
	uint64_t listener_frame = UINT64_MAX;
	uint64_t listener_ticks = 0;
	std::vector<int32_t> collected;
	// Stats.
	uint64_t update_usec_last = 0;
	uint64_t update_usec_total = 0;
	uint64_t updates = 0;
	uint64_t posted = 0;
	uint64_t refused = 0;
	uint64_t finished_count = 0;
	// Live Link: which object each traced voice belongs to ((graph path, trace id)).
	std::map<std::pair<String, int64_t>, String> trace_owner;
	std::deque<std::pair<String, int64_t>> trace_ended;

	void _ensure_hooked();
	void _on_process_frame();
	void _on_tree_exiting();
	void _on_node_exiting(uint64_t p_id);
	BusOut *_bus_out(const String &p_bus, int32_t &r_index);
	void _make_player(BusOut &r_out);
	String _bus_for(const Ref<WaveGraph> &p_graph, const String &p_bus);
	Ref<WaveGraph> _resolve(const Variant &p_graph) const;
	ObjectRec *_object_for(Node *p_node, bool p_create);
	void _read_listeners(bool p_force);
	void _read_object(ObjectRec &r_obj, Node *p_node, float p_delta);
	void _fill_emitter(const ObjectRec *p_obj, wg_emitter &r_e) const;
	void _apply_param(Emission &r_em, const String &p_name, const Variant &p_value);
	// Captures (live_link): a post with its parameters and settings, object
	// transforms and the listener.
	void _record_post(const Emission &p_em, const ObjectRec *p_obj, const Dictionary &p_params);
	void _record_transform(const ObjectRec &p_obj);
	void _record_listener();
	void _collect();
	void _forget(int64_t p_handle);
	void _stop_emission(Emission &r_em, double p_fade);
	Settings _settings_from(const Settings &p_base, const Dictionary &p_settings, bool p_2d) const;

protected:
	static void _bind_methods();

public:
	static WaveGraphServer *get_singleton() { return singleton; }
	static WaveGraphServer *get_singleton_object() { return singleton; }
	WaveGraphServer();
	~WaveGraphServer();
	// Module shutdown: every voice and mixer goes (no thread mixes them any more).
	void shutdown();

	int64_t post(const Variant &p_graph, Node *p_node, const Dictionary &p_params, const String &p_bus);
	void stop(int64_t p_handle, double p_fade);
	void stop_all(Node *p_node, double p_fade);
	void stop_everything(double p_fade);
	bool set_parameter(const Variant &p_target, const String &p_name, const Variant &p_value);
	Variant get_parameter(const Variant &p_target, const String &p_name) const;
	bool fire(const Variant &p_target, const String &p_trigger);
	bool is_playing(int64_t p_handle) const;
	PackedInt64Array get_handles(Node *p_node) const;
	Node *get_node(int64_t p_handle) const;
	void configure(Node *p_node, const Dictionary &p_settings);
	void set_defaults(bool p_2d, const Dictionary &p_settings);
	void set_listener(Node *p_node);
	Node *get_listener() const;
	void set_category_bus(const String &p_category, const String &p_bus);
	void set_default_bus(const String &p_bus) { default_bus = p_bus; }
	String get_default_bus() const { return default_bus; }
	void set_output_enabled(bool p_enabled);
	bool get_output_enabled() const { return output_enabled; }
	void set_auto_update(bool p_enabled);
	bool get_auto_update() const { return auto_update; }
	void update(double p_delta);
	PackedVector2Array mix(int32_t p_frames, const String &p_bus);
	Vector2 get_gains(int64_t p_handle) const;
	int32_t get_voice_count() const { return int32_t(emissions.size()); }
	// Nodes with sounds playing (WaveGraphAcoustics casts their occlusion rays).
	Array get_nodes() const;
	// How much quieter full occlusion counts for virtual voices and stealing.
	void set_occlusion_db(float p_db);
	float get_occlusion_db() const { return occlusion_db; }
	// Threads that render the posted voices of each bus (docs: runtime.md
	// "CPU and threads"): 1 (default), n, or 0 for one per core but one.
	// Bit-identical to one thread. Returns the threads in use.
	int32_t set_voice_threads(int32_t p_threads);
	int32_t get_voice_threads() const { return voice_threads; }
	int32_t get_object_count() const;
	Dictionary get_stats() const;
	void reset_stats();
	Array get_emitters(int32_t p_max = -1) const; // Live Link / MCP: objects with sounds (p_max < 0: all)

	// Live Link: the object a graph's traced voice belongs to ("" when none).
	String owner_of(const String &p_graph_path, int64_t p_trace_id) const;
	// Where a sound is and how loud its distance leaves it (live_flag.h). False: it is gone.
	struct SoundInfo {
		String object, bus;
		const char *kind = "none"; // "3d", "2d"
		double distance = -1.0;
		double gain = 1.0;
	};
	bool get_sound_info(int64_t p_handle, SoundInfo &r_info) const;
};

} // namespace godot
