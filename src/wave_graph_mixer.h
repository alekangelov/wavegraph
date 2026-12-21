// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — game mixing on top of Godot's buses: snapshots, ducking rules,
// voice categories (limits and stealing), virtual voices and HDR.
// Guide: docs/mixing.md. The mix logic (voice registry, duck envelopes, HDR,
// snapshot blending) runs in the WaveGraph runtime.
//
// Everything here runs on the main thread. The audio thread only sees the
// voice registry (mix_registry.h): atomics the mixer writes (category gains,
// the virtual threshold, per-voice audibility) and voices read.

#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include "runtime_api.h"

#include <map>
#include <vector>

namespace godot {

// A mix state: bus volumes, mutes, effect enables and effect parameters.
// buses = { "Music": { "volume_db": -12.0, "mute": false,
//                       "effects": { 0: { "enabled": true, "cutoff_hz": 600.0 } } } }
// A snapshot only touches what it names; everything else keeps its value.
class WaveGraphMixSnapshot : public Resource {
	GDCLASS(WaveGraphMixSnapshot, Resource)

	Dictionary buses;
	Dictionary vcas; // VCA name -> { "volume_db": float } (docs/mixing.md "VCAs")
	String accessibility_profile; // a hearing profile blended in by the snapshot's weight ("" none)

	Dictionary _bus(const String &p_bus);

protected:
	static void _bind_methods();

public:
	void set_buses(const Dictionary &p_buses);
	Dictionary get_buses() const;

	void set_bus_volume_db(const String &p_bus, float p_db);
	void set_bus_mute(const String &p_bus, bool p_mute);
	void set_effect_enabled(const String &p_bus, int32_t p_effect, bool p_enabled);
	void set_effect_parameter(const String &p_bus, int32_t p_effect, const String &p_parameter, float p_value);
	void clear_bus(const String &p_bus);
	PackedStringArray get_bus_names() const;

	void set_vcas(const Dictionary &p_vcas);
	Dictionary get_vcas() const;
	void set_vca_volume_db(const String &p_vca, float p_db);
	void clear_vca(const String &p_vca);
	PackedStringArray get_vca_names() const;

	void set_accessibility_profile(const String &p_profile);
	String get_accessibility_profile() const { return accessibility_profile; }
};

// Ducking: while the trigger (a bus's peak level, or the loudest voice of a
// voice category) is above threshold_db, the target buses move down by
// amount_db over attack_ms; they come back over release_ms after hold_ms.
class WaveGraphDuckRule : public Resource {
	GDCLASS(WaveGraphDuckRule, Resource)

	String trigger_bus;
	String trigger_category;
	PackedStringArray target_buses;
	float amount_db = -12.0f;
	float threshold_db = -40.0f;
	float attack_ms = 50.0f;
	float release_ms = 500.0f;
	float hold_ms = 150.0f;

protected:
	static void _bind_methods();

public:
	void set_trigger_bus(const String &p_bus) { trigger_bus = p_bus; }
	String get_trigger_bus() const { return trigger_bus; }
	void set_trigger_category(const String &p_category) { trigger_category = p_category; }
	String get_trigger_category() const { return trigger_category; }
	void set_target_buses(const PackedStringArray &p_buses) { target_buses = p_buses; }
	PackedStringArray get_target_buses() const { return target_buses; }
	void set_amount_db(float p_db) { amount_db = p_db; }
	float get_amount_db() const { return amount_db; }
	void set_threshold_db(float p_db) { threshold_db = p_db; }
	float get_threshold_db() const { return threshold_db; }
	void set_attack_ms(float p_ms) { attack_ms = p_ms; }
	float get_attack_ms() const { return attack_ms; }
	void set_release_ms(float p_ms) { release_ms = p_ms; }
	float get_release_ms() const { return release_ms; }
	void set_hold_ms(float p_ms) { hold_ms = p_ms; }
	float get_hold_ms() const { return hold_ms; }
};

// The project's mix setup, saved as a .tres: voice categories (limits, steal
// policies, HDR priorities), the duck rules that run from the start, the
// virtual voice threshold and HDR. WaveGraphMixer applies the file named by
// the project setting wavegraph/mixing/settings (default
// res://wavegraph_mix.tres) when the game starts; WaveGraph Studio edits it.
class WaveGraphMixSettings : public Resource {
	GDCLASS(WaveGraphMixSettings, Resource)

	Dictionary categories; // name -> { max_voices, steal, hdr_priority, bus }
	PackedStringArray duck_rules; // res:// paths of WaveGraphDuckRule files
	float virtual_threshold_db = -60.0f;
	bool hdr_enabled = false;
	float hdr_window_db = 30.0f;
	float hdr_ratio = 0.5f;
	float hdr_release_db_per_second = 15.0f;
	String loudness_platform;
	float loudness_target_lufs = -23.0f;
	float loudness_tolerance_lu = 1.0f;
	Dictionary vcas; // name -> { buses, categories, volume_db, mute }
	// Accessibility (docs/mixing.md "Accessibility"): startup profile and
	// listener settings, and the categories that count as dialogue.
	String accessibility_profile;
	float accessibility_amount = 1.0f;
	bool accessibility_mono = false;
	float accessibility_mono_law_db = -3.0f;
	float accessibility_balance = 0.0f;
	PackedStringArray accessibility_dialogue_categories; // empty: "dialogue"

protected:
	static void _bind_methods();

public:
	void set_vcas(const Dictionary &p_vcas) { vcas = p_vcas; }
	Dictionary get_vcas() const { return vcas; }
	void set_categories(const Dictionary &p_categories) { categories = p_categories; }
	Dictionary get_categories() const { return categories; }
	void set_duck_rules(const PackedStringArray &p_paths) { duck_rules = p_paths; }
	PackedStringArray get_duck_rules() const { return duck_rules; }
	void set_virtual_threshold_db(float p_db) { virtual_threshold_db = p_db; }
	float get_virtual_threshold_db() const { return virtual_threshold_db; }
	void set_hdr_enabled(bool p_enabled) { hdr_enabled = p_enabled; }
	bool get_hdr_enabled() const { return hdr_enabled; }
	void set_hdr_window_db(float p_db) { hdr_window_db = p_db; }
	float get_hdr_window_db() const { return hdr_window_db; }
	void set_hdr_ratio(float p_ratio) { hdr_ratio = p_ratio; }
	float get_hdr_ratio() const { return hdr_ratio; }
	void set_hdr_release_db_per_second(float p_db) { hdr_release_db_per_second = p_db; }
	float get_hdr_release_db_per_second() const { return hdr_release_db_per_second; }
	void set_loudness_platform(const String &p_platform) { loudness_platform = p_platform; }
	String get_loudness_platform() const { return loudness_platform; }
	void set_loudness_target_lufs(float p_lufs) { loudness_target_lufs = p_lufs; }
	float get_loudness_target_lufs() const { return loudness_target_lufs; }
	void set_loudness_tolerance_lu(float p_lu) { loudness_tolerance_lu = p_lu; }
	float get_loudness_tolerance_lu() const { return loudness_tolerance_lu; }
	void set_accessibility_profile(const String &p_profile) { accessibility_profile = p_profile; }
	String get_accessibility_profile() const { return accessibility_profile; }
	void set_accessibility_amount(float p_amount) { accessibility_amount = p_amount; }
	float get_accessibility_amount() const { return accessibility_amount; }
	void set_accessibility_mono(bool p_mono) { accessibility_mono = p_mono; }
	bool get_accessibility_mono() const { return accessibility_mono; }
	void set_accessibility_mono_law_db(float p_db) { accessibility_mono_law_db = p_db; }
	float get_accessibility_mono_law_db() const { return accessibility_mono_law_db; }
	void set_accessibility_balance(float p_balance) { accessibility_balance = p_balance; }
	float get_accessibility_balance() const { return accessibility_balance; }
	void set_accessibility_dialogue_categories(const PackedStringArray &p_names) { accessibility_dialogue_categories = p_names; }
	PackedStringArray get_accessibility_dialogue_categories() const { return accessibility_dialogue_categories; }
};

class WaveGraph;

class WaveGraphMixer : public Object {
	GDCLASS(WaveGraphMixer, Object)

	static WaveGraphMixer *singleton;

	struct SnapshotEntry {
		Ref<WaveGraphMixSnapshot> snapshot;
		int32_t priority = 0;
		uint64_t seq = 0;
		float fade = 0.0f; // 0..1, the push/pop fade
		float fade_target = 1.0f;
		float fade_rate = 0.0f; // per second; 0 = instant
		float blend = 1.0f; // 0..1, set_snapshot_weight
		float blend_target = 1.0f;
		float blend_rate = 0.0f;
		float weight() const { return fade * blend; }
	};
	std::vector<SnapshotEntry> snapshots;
	uint64_t next_seq = 0;

	struct DuckState {
		Ref<WaveGraphDuckRule> rule;
		wg_duck_state envelope = { 0.0f, 0.0f, -200.0f };
	};
	std::vector<DuckState> ducks;

	struct ParamState {
		double base = 0.0;
		double written = 0.0;
		bool has_written = false;
	};
	struct BusState {
		float base_db = 0.0f;
		bool base_mute = false;
		float written_db = 0.0f;
		bool written_mute = false;
		bool has_written = false;
		int32_t index = -1; // bus index when last written (a renamed bus is restored through it)
		std::map<int32_t, ParamState> enabled; // per effect index (0/1)
		std::map<std::pair<int32_t, String>, ParamState> params;
	};
	std::map<String, BusState> buses;

	// VCAs (docs/mixing.md "VCAs"): the level set here (base), faded, then
	// blended with the active snapshots' levels like a bus volume. The
	// runtime applies it to the VCA's categories; _apply_buses adds it to
	// the VCA's buses.
	struct VcaState {
		PackedStringArray buses;
		PackedStringArray categories;
		float base_db = 0.0f; // fade target
		float level_db = 0.0f; // the base now (fading)
		float fade_rate = 0.0f; // dB per second, 0 = instant
		bool mute = false;
		float applied_db = 1e9f; // what the runtime has
		bool applied_mute = false;
	};
	std::map<String, VcaState> vcas;
	void _push_vca(const String &p_name, const VcaState &p_state);
	void _update_vcas(float p_delta);

	struct PlayerRef {
		uint64_t id = 0;
	};
	std::vector<PlayerRef> players;

	// HDR
	bool hdr_enabled = false;
	float hdr_window_db = 30.0f;
	float hdr_release_db_per_second = 15.0f;
	float hdr_ratio = 0.5f;
	float hdr_top_db = -200.0f;
	std::vector<Ref<WaveGraphDuckRule>> settings_rules; // added by apply_settings()

	// Accessibility (docs/mixing.md "Accessibility"): the player's profile
	// is the top layer over snapshots that name one; layers fade like
	// snapshots. The blend drives the runtime's output stage (an effect on
	// accessibility_bus) and the category levels.
	struct A11yLayer {
		int32_t profile = 0;
		float fade = 0.0f;
		float fade_target = 1.0f;
		float fade_rate = 0.0f;
	};
	std::vector<A11yLayer> a11y_layers;
	String a11y_profile; // the player's choice ("" / "off": none)
	float a11y_amount = 1.0f;
	bool a11y_mono = false;
	float a11y_mono_law_db = -3.0f;
	float a11y_balance = 0.0f;
	String a11y_bus = "Master";
	wg_accessibility_params a11y_params = {};
	bool a11y_active = false; // the stage and effect exist
	bool a11y_categories_on = false; // category levels were written
	Ref<Resource> a11y_effect; // AudioEffectWaveGraphAccessibility
	std::map<String, Ref<WaveGraphMixSnapshot>> a11y_snapshots; // built-in, by profile id
	void _update_accessibility(float p_delta);
	void _a11y_attach();
	void _a11y_detach();

	bool auto_update = true;
	bool hooked = false;
	uint64_t last_ticks_usec = 0;

	SnapshotEntry *_find(const Ref<WaveGraphMixSnapshot> &p_snapshot);
	void _ensure_hooked();
	void _on_process_frame();
	void _on_tree_exiting();
	void _update_players();
	void _update_ducks(float p_delta);
	void _update_hdr(float p_delta);
	void _apply_buses();
	static void _restore_bus(int32_t p_index, BusState &p_state);
	std::vector<const SnapshotEntry *> _ordered() const;

protected:
	static void _bind_methods();

public:
	static WaveGraphMixer *get_singleton() { return singleton; }
	static WaveGraphMixer *get_singleton_object();
	WaveGraphMixer();
	~WaveGraphMixer();

	// Snapshots
	void push_snapshot(const Ref<WaveGraphMixSnapshot> &p_snapshot, float p_fade_ms, int32_t p_priority);
	void pop_snapshot(const Ref<WaveGraphMixSnapshot> &p_snapshot, float p_fade_ms);
	void set_snapshot_weight(const Ref<WaveGraphMixSnapshot> &p_snapshot, float p_weight, float p_fade_ms);
	float get_snapshot_weight(const Ref<WaveGraphMixSnapshot> &p_snapshot) const;
	bool is_snapshot_active(const Ref<WaveGraphMixSnapshot> &p_snapshot) const;
	TypedArray<WaveGraphMixSnapshot> get_active_snapshots() const;
	void clear_snapshots(float p_fade_ms);

	// Ducking
	void add_duck_rule(const Ref<WaveGraphDuckRule> &p_rule);
	void remove_duck_rule(const Ref<WaveGraphDuckRule> &p_rule);
	float get_duck_db(const Ref<WaveGraphDuckRule> &p_rule) const;

	// Voice categories
	void set_category(const String &p_category, const Dictionary &p_config);
	Dictionary get_category(const String &p_category) const;
	int32_t get_category_voice_count(const String &p_category) const;
	float get_category_gain_db(const String &p_category) const;
	int32_t get_voice_count() const;
	int32_t get_virtual_voice_count() const;
	void set_virtual_threshold_db(float p_db);
	float get_virtual_threshold_db() const;

	// Players whose volume, bus and distance feed virtual voices and stealing.
	void track_player(Node *p_player);
	void untrack_player(Node *p_player);

	// HDR
	void set_hdr_enabled(bool p_enabled);
	bool get_hdr_enabled() const { return hdr_enabled; }
	void set_hdr_window_db(float p_db) { hdr_window_db = p_db; }
	float get_hdr_window_db() const { return hdr_window_db; }
	void set_hdr_release_db_per_second(float p_db) { hdr_release_db_per_second = p_db; }
	float get_hdr_release_db_per_second() const { return hdr_release_db_per_second; }
	void set_hdr_ratio(float p_ratio) { hdr_ratio = p_ratio; }
	float get_hdr_ratio() const { return hdr_ratio; }
	float get_hdr_top_db() const { return hdr_top_db; }

	// Mix settings: categories, virtual threshold, HDR and duck rules. Rules a
	// previous apply_settings() added are removed first.
	void apply_settings(const Ref<WaveGraphMixSettings> &p_settings);
	// Applies the file named by wavegraph/mixing/settings, when it exists.
	// Runs once at startup; returns true when a file was applied.
	bool apply_project_settings();

	// VCAs: config = { "buses": [...], "categories": [...], "volume_db": 0.0, "mute": false }
	void set_vca(const String &p_name, const Dictionary &p_config);
	void remove_vca(const String &p_name);
	Dictionary get_vca(const String &p_name) const;
	PackedStringArray get_vca_names() const;
	void set_vca_volume_db(const String &p_name, float p_db, float p_fade_ms);
	float get_vca_volume_db(const String &p_name) const; // with snapshots
	void set_vca_mute(const String &p_name, bool p_mute);

	// Lite voices (docs/performance.md "Many voices"): process-wide switch,
	// for A/B tests; on by default.
	void set_lite_voices_enabled(bool p_enabled);
	bool get_lite_voices_enabled() const;
	// { "lite": bool, "reason": String } for a graph's voices.
	Dictionary get_graph_lite_info(const Ref<WaveGraph> &p_graph) const;
	// Allocation stats per memory tag: { "voices": { bytes, peak, allocations,
	// budget, over_budget }, ..., "hooked": bool }.
	Dictionary get_allocation_stats() const;
	void set_allocation_budget(const String &p_tag, int64_t p_bytes);

	// Accessibility (docs/mixing.md "Accessibility"): hearing profiles, mono
	// fold, balance. Free; the runtime's output stage on accessibility_bus.
	void set_accessibility_profile(const String &p_profile, float p_fade_ms);
	String get_accessibility_profile() const { return a11y_profile; }
	void set_accessibility_amount(float p_amount);
	float get_accessibility_amount() const { return a11y_amount; }
	void set_accessibility_mono(bool p_mono);
	bool get_accessibility_mono() const { return a11y_mono; }
	void set_accessibility_mono_law_db(float p_db);
	float get_accessibility_mono_law_db() const { return a11y_mono_law_db; }
	void set_accessibility_balance(float p_balance);
	float get_accessibility_balance() const { return a11y_balance; }
	void set_accessibility_bus(const String &p_bus);
	String get_accessibility_bus() const { return a11y_bus; }
	void set_accessibility_dialogue_categories(const PackedStringArray &p_names);
	PackedStringArray get_accessibility_dialogue_categories() const;
	Array get_accessibility_profiles() const;
	// A built-in snapshot that blends the profile in (same object per id).
	Ref<WaveGraphMixSnapshot> get_accessibility_snapshot(const String &p_profile);
	// The blended parameters in effect now (what the stage ramps to).
	Dictionary get_accessibility_params() const;
	// { correlation, fold_db, input_db, input_peak_db, output_peak_db,
	//   gain_reduction_db, transition, active }
	Dictionary get_accessibility_meter() const;

	// Bus control
	void release_bus(const String &p_bus); // restores the bus and stops controlling it
	void reset(); // drops every snapshot, rule and category setting; restores buses

	void set_auto_update(bool p_enabled);
	bool get_auto_update() const { return auto_update; }
	void update(float p_delta);
	Dictionary get_stats() const;
};

} // namespace godot
