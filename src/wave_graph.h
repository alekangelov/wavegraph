// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — the WaveGraph resource (an AudioStream) and its
// playback. The graph document, compiler and voices live in the WaveGraph
// runtime; these classes keep Godot's API (methods, properties, signals,
// parameters/<name>) and forward to it through wavegraph/wg.h.

#pragma once

#include "runtime_api.h"

#include <godot_cpp/classes/audio_frame.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/resource_format_loader.hpp>
#include <godot_cpp/classes/resource_format_saver.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/vector2.hpp>

namespace godot {

class WaveGraph;

class WaveGraphPlayback : public AudioStreamPlayback {
	GDCLASS(WaveGraphPlayback, AudioStreamPlayback)

	friend class WaveGraph;

	Ref<WaveGraph> stream;
	wg_voice *voice = nullptr;

protected:
	static void _bind_methods();

public:
	~WaveGraphPlayback();
	void fire(const String &p_input);
	void set_audibility(float p_linear);
	float get_audibility() const;
	void set_listener_distance(float p_distance);
	float get_listener_distance() const;
	bool is_virtual() const;
	bool was_refused() const;
	String get_category() const;
	int32_t get_priority() const;
	// Lip sync: the mouth for what the listener hears now (docs/lipsync.md).
	// {active, viseme, weights (15), jaw_open, clip_time}.
	Dictionary get_visemes() const;
	// Weights in a viseme set: 0 standard (15), 1 ARKit, 2 rest/A/E/O/M.
	PackedFloat32Array get_viseme_weights(int32_t p_set = 0) const;
	// The raw state (ahead_seconds: see wg_voice_get_visemes).
	bool read_visemes(wg_visemes &r_out) const;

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

class WaveGraph : public AudioStream {
	GDCLASS(WaveGraph, AudioStream)

	friend class WaveGraphPlayback;

	wg_graph *handle = nullptr;

	void _sync() const; // resource path and mix rate into the runtime
	void _adopt(wg_graph *p_handle); // replaces the document graph (bank graphs)

protected:
	static void _bind_methods();

public:
	WaveGraph();
	~WaveGraph();
	wg_graph *get_handle() const { return handle; }
	// Takes over a graph handle the runtime made for this object (dialogue lines).
	void adopt_runtime_graph(wg_graph *p_handle) { _adopt(p_handle); }
	// For a wg_graph the runtime hands back (sub-graph loading).
	static WaveGraph *from_handle(wg_graph *p_handle);

	// One runtime call on this graph (typed JSON both ways).
	Variant call_runtime(const char *p_method, const Array &p_args = Array()) const;

	int32_t add_node(const String &p_type, const Vector2 &p_position);
	void remove_node(int32_t p_id);
	bool has_node(int32_t p_id) const;
	PackedInt32Array get_node_ids() const;
	Dictionary get_node(int32_t p_id) const;
	void set_node_position(int32_t p_id, const Vector2 &p_position);
	void set_node_property(int32_t p_id, const String &p_key, const Variant &p_value);
	Variant get_node_property(int32_t p_id, const String &p_key) const;
	bool restore_node(const Dictionary &p_node);

	String connect_pins(int32_t p_from, const String &p_from_pin, int32_t p_to, const String &p_to_pin);
	void disconnect_pins(int32_t p_from, const String &p_from_pin, int32_t p_to, const String &p_to_pin);
	Array get_connections() const;
	String can_connect(int32_t p_from, const String &p_from_pin, int32_t p_to, const String &p_to_pin) const;

	int32_t add_input(const String &p_name, const String &p_type, const String &p_mode);
	void remove_input(const String &p_name);
	bool rename_input(const String &p_old, const String &p_new);
	void set_input_property(const String &p_name, const String &p_key, const Variant &p_value);
	Array get_inputs() const;

	bool compile();
	Array get_diagnostics() const;
	bool is_playable() const;
	int64_t get_revision() const;
	PackedStringArray get_clip_paths() const;

	Dictionary get_node_pins(int32_t p_id) const;
	int32_t make_subgraph(const PackedInt32Array &p_ids, const String &p_path);
	bool rename_subgraph_pin(int32_t p_node, const String &p_old, const String &p_new);
	int32_t update_subgraph_pin_references(const String &p_path, const String &p_old, const String &p_new);

	String to_text() const;
	Error from_text(const String &p_text);
	void set_document(const String &p_text);
	String get_document() const;

	void set_extra(const String &p_key, const Variant &p_value);
	Variant get_extra(const String &p_key, const Variant &p_default = Variant()) const;

	// Reuse (wave_graph_reuse.cpp): variants (a graph that extends another and
	// stores only overrides) and node presets.
	bool is_variant() const;
	String get_parent_path() const;
	Dictionary get_inheritance() const;
	String get_flattened_text() const;
	String get_node_origin(int32_t p_id) const;
	bool is_overridden(int32_t p_id, const String &p_key = String()) const;
	bool revert_override(int32_t p_id, const String &p_key = String());
	bool revert_input_override(const String &p_input, const String &p_key = String());
	String make_variant_text() const;
	static Array get_factory_presets(const String &p_type = String());
	static Array list_presets(const String &p_type = String(), const String &p_dir = "res://wavegraph_presets");
	bool apply_preset(int32_t p_id, const Dictionary &p_preset);
	Dictionary make_preset(int32_t p_id, const String &p_name) const;
	Dictionary preset_diff(int32_t p_id, const Dictionary &p_preset) const;
	Error save_preset(int32_t p_id, const String &p_name, const String &p_dir = "res://wavegraph_presets") const;
	static void _bind_reuse_methods();

	void set_random_seed(int64_t p_seed);
	int64_t get_random_seed() const;
	void reset_random();
	void set_block_size(int32_t p_frames);
	int32_t get_block_size() const;

	void set_category(const String &p_category);
	String get_category() const;
	void set_priority(int32_t p_priority);
	int32_t get_priority() const;
	void set_virtualize(bool p_enabled);
	bool get_virtualize() const;
	static Dictionary measure_loudness(const String &p_path);

	void set_inspect(bool p_enabled);
	bool get_inspect() const;
	Dictionary get_wire_activity() const;
	Array get_voice_trace() const;
	// p_count voices from that id on, as the runtime writes them (live_flag.h).
	std::string get_voice_trace_text(int64_t p_from, int64_t p_count) const;
	Dictionary get_pin_values() const;
	void fire(const String &p_input);
	PackedFloat32Array get_scope(int32_t p_frames) const;
	static PackedFloat32Array get_clip_peaks(const String &p_path, int32_t p_buckets);
	PackedVector2Array render_voice(const Dictionary &p_inputs, int64_t p_max_frames, const Array &p_changes = Array(), int64_t p_seed = -1);
	Error bounce(const String &p_path, const Dictionary &p_inputs, double p_seconds, const Array &p_changes = Array(), int64_t p_seed = -1, int32_t p_bits = 16);
	static PackedByteArray encode_wav(const PackedVector2Array &p_frames, int32_t p_mix_rate, int32_t p_bits);
	static Ref<AudioStreamWAV> frames_to_stream(const PackedVector2Array &p_frames);
	static PackedFloat32Array get_frame_peaks(const PackedVector2Array &p_frames, int32_t p_buckets);
	Dictionary get_node_costs() const;
	void reset_node_costs();

	static int32_t apply_live_update(const String &p_path, const String &p_text);
	static bool live_message(const String &p_message, const Array &p_data);
	static Error live_record_start(int32_t p_max_events = 8192);
	static Dictionary live_record_stop();
	static bool live_is_recording();
	// "That sounded wrong": sends the last 10 seconds to WaveGraph Studio, like
	// the flag key (live_flag.h). Returns the flag's number, 0 when Live Link
	// is off (always in release exports).
	static int64_t flag_moment(const String &p_note = String());
	// Replays a capture (live_record_stop, or a .wgcap.json from Studio) offline,
	// bit for bit: {ok, samples: PackedVector2Array, frames, rate, hash, voices,
	// musics, events, applied, warnings, summary}. Options: tail, rate,
	// max_frames, graphs {path: text}, from_files, only [paths]. Guide: README
	// "Captures".
	static Dictionary render_capture(const Dictionary &p_capture, const Dictionary &p_options = Dictionary());
	static int32_t get_live_link_port();
	// Global states and parameters (WaveGraphStates; wave_graph_states.cpp).
	static bool set_state(const String &p_group, const String &p_state);
	static String get_state(const String &p_group);
	static void set_global_parameter(const String &p_name, double p_value);
	static double get_global_parameter(const String &p_name);
	static Error live_link_listen(int32_t p_port, bool p_lan = false);
	// With lan, Studio on another machine has to send a code (it's in the
	// output): this one from the next live_link_listen, or "" for a new one.
	static void set_live_link_pairing_code(const String &p_code);
	static String get_live_link_pairing_code(); // "" when none is needed
	static Dictionary live_request(const Dictionary &p_request);
	static double get_clip_length(const String &p_path);
	static void clear_clip_cache();
	int32_t _get_clip_cache_size() const;
	static int64_t _sdk_test_pack(const String &p_action);
	static double find_zero_crossing(const String &p_path, double p_seconds, int32_t p_direction);
	static PackedInt32Array euclidean_pattern(int32_t p_pulses, int32_t p_steps, int32_t p_rotation);
	void clear_voice_trace();
	static Array get_node_catalog();
	static Array get_node_packs();
	static Dictionary get_mix_stats();
	static void reset_mix_stats();
	static Dictionary load_bank(const String &p_path);
	// Banks (wave_graph_banks.cpp): identity and hashes of a bank file, the
	// loaded banks, a graph across loaded banks (a DLC patch over its base),
	// and a whole manifest in its load order.
	static Dictionary get_bank_info(const String &p_path);
	static Array get_loaded_banks();
	static Ref<WaveGraph> find_bank_graph(const String &p_name);
	static Dictionary load_bank_manifest(const String &p_path, bool p_verify = true);
	// Dialogue: plays a line by id on a node (WaveGraphDialogue.post).
	static int64_t post_dialogue(const String &p_id, Object *p_node = nullptr);
	static Dictionary get_memory_stats();
	static void reset_memory_stats();
	static void set_memory_budget(const String &p_category, int64_t p_bytes);
	static bool set_load_policy(const Dictionary &p_policy);
	static void set_audit_force_allocation(bool p_enabled);

	Ref<AudioStreamPlayback> _instantiate_playback() const override;
	String _get_stream_name() const override;
	double _get_length() const override;
	bool _is_monophonic() const override;
	TypedArray<Dictionary> _get_parameter_list() const override;
};

class ResourceFormatLoaderWaveGraph : public ResourceFormatLoader {
	GDCLASS(ResourceFormatLoaderWaveGraph, ResourceFormatLoader)

protected:
	static void _bind_methods() {}

public:
	PackedStringArray _get_recognized_extensions() const override;
	bool _handles_type(const StringName &p_type) const override;
	String _get_resource_type(const String &p_path) const override;
	PackedStringArray _get_dependencies(const String &p_path, bool p_add_types) const override;
	Error _rename_dependencies(const String &p_path, const Dictionary &p_renames) const override;
	Variant _load(const String &p_path, const String &p_original_path, bool p_use_sub_threads, int32_t p_cache_mode) const override;
};

class ResourceFormatSaverWaveGraph : public ResourceFormatSaver {
	GDCLASS(ResourceFormatSaverWaveGraph, ResourceFormatSaver)

protected:
	static void _bind_methods() {}

public:
	Error _save(const Ref<Resource> &p_resource, const String &p_path, uint32_t p_flags) override;
	bool _recognize(const Ref<Resource> &p_resource) const override;
	PackedStringArray _get_recognized_extensions(const Ref<Resource> &p_resource) const override;
};

} // namespace godot
