// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — game mixing: snapshots, ducking, categories, virtual voices, HDR.

#include "wave_graph_mixer.h"

#include "runtime_api.h"

#include <godot_cpp/classes/audio_effect.hpp>
#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/audio_stream_player2d.hpp>
#include <godot_cpp/classes/audio_stream_player3d.hpp>
#include <godot_cpp/classes/camera2d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include "wave_graph.h"
#include "wave_graph_accessibility.h"

#include <algorithm>
#include <cmath>

using namespace godot;

namespace {

// The shared mixing math lives in the WaveGraph runtime (Studio runs it too).
inline float lin_to_db(float p_lin) {
	return wgapi.wg_mix_lin_to_db(p_lin);
}

inline float db_to_lin(float p_db) {
	return wgapi.wg_mix_db_to_lin(p_db);
}

inline float approach(float p_value, float p_target, float p_rate, float p_delta) {
	return wgapi.wg_mix_approach(p_value, p_target, p_rate, p_delta);
}

inline float fade_rate(float p_fade_ms) {
	return p_fade_ms > 0.0f ? 1000.0f / p_fade_ms : 0.0f;
}

double blend_param(const String &p_name, double p_from, double p_to, double p_weight) {
	return wgapi.wg_mix_blend_effect_parameter(p_name.ends_with("_hz") ? 1 : 0, p_from, p_to, p_weight);
}

} // namespace

// ---------------------------------------------------------------------------
// WaveGraphMixSnapshot

void WaveGraphMixSnapshot::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_buses", "buses"), &WaveGraphMixSnapshot::set_buses);
	ClassDB::bind_method(D_METHOD("get_buses"), &WaveGraphMixSnapshot::get_buses);
	ClassDB::bind_method(D_METHOD("set_bus_volume_db", "bus", "volume_db"), &WaveGraphMixSnapshot::set_bus_volume_db);
	ClassDB::bind_method(D_METHOD("set_bus_mute", "bus", "mute"), &WaveGraphMixSnapshot::set_bus_mute);
	ClassDB::bind_method(D_METHOD("set_effect_enabled", "bus", "effect", "enabled"), &WaveGraphMixSnapshot::set_effect_enabled);
	ClassDB::bind_method(D_METHOD("set_effect_parameter", "bus", "effect", "parameter", "value"), &WaveGraphMixSnapshot::set_effect_parameter);
	ClassDB::bind_method(D_METHOD("clear_bus", "bus"), &WaveGraphMixSnapshot::clear_bus);
	ClassDB::bind_method(D_METHOD("get_bus_names"), &WaveGraphMixSnapshot::get_bus_names);
	ClassDB::bind_method(D_METHOD("set_vcas", "vcas"), &WaveGraphMixSnapshot::set_vcas);
	ClassDB::bind_method(D_METHOD("get_vcas"), &WaveGraphMixSnapshot::get_vcas);
	ClassDB::bind_method(D_METHOD("set_vca_volume_db", "vca", "volume_db"), &WaveGraphMixSnapshot::set_vca_volume_db);
	ClassDB::bind_method(D_METHOD("clear_vca", "vca"), &WaveGraphMixSnapshot::clear_vca);
	ClassDB::bind_method(D_METHOD("get_vca_names"), &WaveGraphMixSnapshot::get_vca_names);
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "buses"), "set_buses", "get_buses");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "vcas"), "set_vcas", "get_vcas");
	ClassDB::bind_method(D_METHOD("set_accessibility_profile", "profile"), &WaveGraphMixSnapshot::set_accessibility_profile);
	ClassDB::bind_method(D_METHOD("get_accessibility_profile"), &WaveGraphMixSnapshot::get_accessibility_profile);
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "accessibility_profile", PROPERTY_HINT_ENUM_SUGGESTION, "mild_hf_loss,moderate_hf_loss,low_frequency_loss,tinnitus,dialogue_clarity,night_mode"), "set_accessibility_profile", "get_accessibility_profile");
}

void WaveGraphMixSnapshot::set_accessibility_profile(const String &p_profile) {
	accessibility_profile = p_profile;
	emit_changed();
}

void WaveGraphMixSnapshot::set_vcas(const Dictionary &p_vcas) {
	vcas = p_vcas;
	emit_changed();
}

Dictionary WaveGraphMixSnapshot::get_vcas() const {
	return vcas;
}

void WaveGraphMixSnapshot::set_vca_volume_db(const String &p_vca, float p_db) {
	if (!vcas.has(p_vca)) {
		vcas[p_vca] = Dictionary();
	}
	Dictionary v = vcas[p_vca];
	v["volume_db"] = p_db;
	emit_changed();
}

void WaveGraphMixSnapshot::clear_vca(const String &p_vca) {
	vcas.erase(p_vca);
	emit_changed();
}

PackedStringArray WaveGraphMixSnapshot::get_vca_names() const {
	PackedStringArray out;
	const Array keys = vcas.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		out.push_back(String(keys[i]));
	}
	return out;
}

Dictionary WaveGraphMixSnapshot::_bus(const String &p_bus) {
	if (!buses.has(p_bus)) {
		buses[p_bus] = Dictionary();
	}
	return buses[p_bus]; // shared: edits land in buses
}

void WaveGraphMixSnapshot::set_buses(const Dictionary &p_buses) {
	buses = p_buses;
	emit_changed();
}

Dictionary WaveGraphMixSnapshot::get_buses() const {
	return buses;
}

void WaveGraphMixSnapshot::set_bus_volume_db(const String &p_bus, float p_db) {
	Dictionary b = _bus(p_bus);
	b["volume_db"] = p_db;
	emit_changed();
}

void WaveGraphMixSnapshot::set_bus_mute(const String &p_bus, bool p_mute) {
	Dictionary b = _bus(p_bus);
	b["mute"] = p_mute;
	emit_changed();
}

void WaveGraphMixSnapshot::set_effect_enabled(const String &p_bus, int32_t p_effect, bool p_enabled) {
	Dictionary b = _bus(p_bus);
	if (!b.has("effects")) {
		b["effects"] = Dictionary();
	}
	Dictionary effects = b["effects"];
	if (!effects.has(p_effect)) {
		effects[p_effect] = Dictionary();
	}
	Dictionary e = effects[p_effect];
	e["enabled"] = p_enabled;
	emit_changed();
}

void WaveGraphMixSnapshot::set_effect_parameter(const String &p_bus, int32_t p_effect, const String &p_parameter, float p_value) {
	ERR_FAIL_COND_MSG(p_parameter == "enabled", "Use set_effect_enabled() for \"enabled\".");
	Dictionary b = _bus(p_bus);
	if (!b.has("effects")) {
		b["effects"] = Dictionary();
	}
	Dictionary effects = b["effects"];
	if (!effects.has(p_effect)) {
		effects[p_effect] = Dictionary();
	}
	Dictionary e = effects[p_effect];
	e[p_parameter] = p_value;
	emit_changed();
}

void WaveGraphMixSnapshot::clear_bus(const String &p_bus) {
	buses.erase(p_bus);
	emit_changed();
}

PackedStringArray WaveGraphMixSnapshot::get_bus_names() const {
	PackedStringArray out;
	const Array keys = buses.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		out.push_back(String(keys[i]));
	}
	return out;
}

// ---------------------------------------------------------------------------
// WaveGraphDuckRule

void WaveGraphDuckRule::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_trigger_bus", "bus"), &WaveGraphDuckRule::set_trigger_bus);
	ClassDB::bind_method(D_METHOD("get_trigger_bus"), &WaveGraphDuckRule::get_trigger_bus);
	ClassDB::bind_method(D_METHOD("set_trigger_category", "category"), &WaveGraphDuckRule::set_trigger_category);
	ClassDB::bind_method(D_METHOD("get_trigger_category"), &WaveGraphDuckRule::get_trigger_category);
	ClassDB::bind_method(D_METHOD("set_target_buses", "buses"), &WaveGraphDuckRule::set_target_buses);
	ClassDB::bind_method(D_METHOD("get_target_buses"), &WaveGraphDuckRule::get_target_buses);
	ClassDB::bind_method(D_METHOD("set_amount_db", "db"), &WaveGraphDuckRule::set_amount_db);
	ClassDB::bind_method(D_METHOD("get_amount_db"), &WaveGraphDuckRule::get_amount_db);
	ClassDB::bind_method(D_METHOD("set_threshold_db", "db"), &WaveGraphDuckRule::set_threshold_db);
	ClassDB::bind_method(D_METHOD("get_threshold_db"), &WaveGraphDuckRule::get_threshold_db);
	ClassDB::bind_method(D_METHOD("set_attack_ms", "ms"), &WaveGraphDuckRule::set_attack_ms);
	ClassDB::bind_method(D_METHOD("get_attack_ms"), &WaveGraphDuckRule::get_attack_ms);
	ClassDB::bind_method(D_METHOD("set_release_ms", "ms"), &WaveGraphDuckRule::set_release_ms);
	ClassDB::bind_method(D_METHOD("get_release_ms"), &WaveGraphDuckRule::get_release_ms);
	ClassDB::bind_method(D_METHOD("set_hold_ms", "ms"), &WaveGraphDuckRule::set_hold_ms);
	ClassDB::bind_method(D_METHOD("get_hold_ms"), &WaveGraphDuckRule::get_hold_ms);
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "trigger_bus"), "set_trigger_bus", "get_trigger_bus");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "trigger_category"), "set_trigger_category", "get_trigger_category");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "target_buses"), "set_target_buses", "get_target_buses");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "amount_db", PROPERTY_HINT_RANGE, "-80,0,0.1,suffix:dB"), "set_amount_db", "get_amount_db");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "threshold_db", PROPERTY_HINT_RANGE, "-80,0,0.1,suffix:dB"), "set_threshold_db", "get_threshold_db");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "attack_ms", PROPERTY_HINT_RANGE, "0,5000,1,suffix:ms"), "set_attack_ms", "get_attack_ms");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "release_ms", PROPERTY_HINT_RANGE, "0,10000,1,suffix:ms"), "set_release_ms", "get_release_ms");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hold_ms", PROPERTY_HINT_RANGE, "0,10000,1,suffix:ms"), "set_hold_ms", "get_hold_ms");
}

// ---------------------------------------------------------------------------
// WaveGraphMixSettings

void WaveGraphMixSettings::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_categories", "categories"), &WaveGraphMixSettings::set_categories);
	ClassDB::bind_method(D_METHOD("get_categories"), &WaveGraphMixSettings::get_categories);
	ClassDB::bind_method(D_METHOD("set_duck_rules", "paths"), &WaveGraphMixSettings::set_duck_rules);
	ClassDB::bind_method(D_METHOD("get_duck_rules"), &WaveGraphMixSettings::get_duck_rules);
	ClassDB::bind_method(D_METHOD("set_virtual_threshold_db", "db"), &WaveGraphMixSettings::set_virtual_threshold_db);
	ClassDB::bind_method(D_METHOD("get_virtual_threshold_db"), &WaveGraphMixSettings::get_virtual_threshold_db);
	ClassDB::bind_method(D_METHOD("set_hdr_enabled", "enabled"), &WaveGraphMixSettings::set_hdr_enabled);
	ClassDB::bind_method(D_METHOD("get_hdr_enabled"), &WaveGraphMixSettings::get_hdr_enabled);
	ClassDB::bind_method(D_METHOD("set_hdr_window_db", "db"), &WaveGraphMixSettings::set_hdr_window_db);
	ClassDB::bind_method(D_METHOD("get_hdr_window_db"), &WaveGraphMixSettings::get_hdr_window_db);
	ClassDB::bind_method(D_METHOD("set_hdr_ratio", "ratio"), &WaveGraphMixSettings::set_hdr_ratio);
	ClassDB::bind_method(D_METHOD("get_hdr_ratio"), &WaveGraphMixSettings::get_hdr_ratio);
	ClassDB::bind_method(D_METHOD("set_hdr_release_db_per_second", "db"), &WaveGraphMixSettings::set_hdr_release_db_per_second);
	ClassDB::bind_method(D_METHOD("get_hdr_release_db_per_second"), &WaveGraphMixSettings::get_hdr_release_db_per_second);
	ClassDB::bind_method(D_METHOD("set_loudness_platform", "platform"), &WaveGraphMixSettings::set_loudness_platform);
	ClassDB::bind_method(D_METHOD("get_loudness_platform"), &WaveGraphMixSettings::get_loudness_platform);
	ClassDB::bind_method(D_METHOD("set_loudness_target_lufs", "lufs"), &WaveGraphMixSettings::set_loudness_target_lufs);
	ClassDB::bind_method(D_METHOD("get_loudness_target_lufs"), &WaveGraphMixSettings::get_loudness_target_lufs);
	ClassDB::bind_method(D_METHOD("set_loudness_tolerance_lu", "lu"), &WaveGraphMixSettings::set_loudness_tolerance_lu);
	ClassDB::bind_method(D_METHOD("get_loudness_tolerance_lu"), &WaveGraphMixSettings::get_loudness_tolerance_lu);
	// Property order is the file order (mix_doc.cpp writes the same order).
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "categories"), "set_categories", "get_categories");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "duck_rules", PROPERTY_HINT_TYPE_STRING, String::num_int64(Variant::STRING) + "/" + String::num_int64(PROPERTY_HINT_FILE) + ":*.tres,*.res"), "set_duck_rules", "get_duck_rules");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "virtual_threshold_db", PROPERTY_HINT_RANGE, "-120,0,0.1,suffix:dB"), "set_virtual_threshold_db", "get_virtual_threshold_db");
	ADD_GROUP("HDR", "hdr_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "hdr_enabled"), "set_hdr_enabled", "get_hdr_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hdr_window_db", PROPERTY_HINT_RANGE, "1,96,0.1,suffix:dB"), "set_hdr_window_db", "get_hdr_window_db");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hdr_ratio", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_hdr_ratio", "get_hdr_ratio");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hdr_release_db_per_second", PROPERTY_HINT_RANGE, "0.1,200,0.1,suffix:dB/s"), "set_hdr_release_db_per_second", "get_hdr_release_db_per_second");
	ADD_GROUP("Loudness (authoring)", "loudness_");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "loudness_platform"), "set_loudness_platform", "get_loudness_platform");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "loudness_target_lufs", PROPERTY_HINT_RANGE, "-40,0,0.1,suffix:LUFS"), "set_loudness_target_lufs", "get_loudness_target_lufs");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "loudness_tolerance_lu", PROPERTY_HINT_RANGE, "0,10,0.1,suffix:LU"), "set_loudness_tolerance_lu", "get_loudness_tolerance_lu");
	ClassDB::bind_method(D_METHOD("set_vcas", "vcas"), &WaveGraphMixSettings::set_vcas);
	ClassDB::bind_method(D_METHOD("get_vcas"), &WaveGraphMixSettings::get_vcas);
	ADD_GROUP("", "");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "vcas"), "set_vcas", "get_vcas");
	ClassDB::bind_method(D_METHOD("set_accessibility_profile", "profile"), &WaveGraphMixSettings::set_accessibility_profile);
	ClassDB::bind_method(D_METHOD("get_accessibility_profile"), &WaveGraphMixSettings::get_accessibility_profile);
	ClassDB::bind_method(D_METHOD("set_accessibility_amount", "amount"), &WaveGraphMixSettings::set_accessibility_amount);
	ClassDB::bind_method(D_METHOD("get_accessibility_amount"), &WaveGraphMixSettings::get_accessibility_amount);
	ClassDB::bind_method(D_METHOD("set_accessibility_mono", "mono"), &WaveGraphMixSettings::set_accessibility_mono);
	ClassDB::bind_method(D_METHOD("get_accessibility_mono"), &WaveGraphMixSettings::get_accessibility_mono);
	ClassDB::bind_method(D_METHOD("set_accessibility_mono_law_db", "db"), &WaveGraphMixSettings::set_accessibility_mono_law_db);
	ClassDB::bind_method(D_METHOD("get_accessibility_mono_law_db"), &WaveGraphMixSettings::get_accessibility_mono_law_db);
	ClassDB::bind_method(D_METHOD("set_accessibility_balance", "balance"), &WaveGraphMixSettings::set_accessibility_balance);
	ClassDB::bind_method(D_METHOD("get_accessibility_balance"), &WaveGraphMixSettings::get_accessibility_balance);
	ClassDB::bind_method(D_METHOD("set_accessibility_dialogue_categories", "categories"), &WaveGraphMixSettings::set_accessibility_dialogue_categories);
	ClassDB::bind_method(D_METHOD("get_accessibility_dialogue_categories"), &WaveGraphMixSettings::get_accessibility_dialogue_categories);
	// After vcas, in this order (mix_doc.cpp writes the same order).
	ADD_GROUP("Accessibility", "accessibility_");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "accessibility_profile", PROPERTY_HINT_ENUM_SUGGESTION, "off,mild_hf_loss,moderate_hf_loss,low_frequency_loss,tinnitus,dialogue_clarity,night_mode"), "set_accessibility_profile", "get_accessibility_profile");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "accessibility_amount", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_accessibility_amount", "get_accessibility_amount");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "accessibility_mono"), "set_accessibility_mono", "get_accessibility_mono");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "accessibility_mono_law_db", PROPERTY_HINT_RANGE, "-6,0,0.1,suffix:dB"), "set_accessibility_mono_law_db", "get_accessibility_mono_law_db");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "accessibility_balance", PROPERTY_HINT_RANGE, "-1,1,0.01"), "set_accessibility_balance", "get_accessibility_balance");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "accessibility_dialogue_categories"), "set_accessibility_dialogue_categories", "get_accessibility_dialogue_categories");
}

// ---------------------------------------------------------------------------
// WaveGraphMixer

WaveGraphMixer *WaveGraphMixer::singleton = nullptr;

WaveGraphMixer::WaveGraphMixer() {
	// The first one is the engine singleton (register_types); others (the
	// editor's doc generator instantiates every class) must not take its place.
	if (!singleton) {
		singleton = this;
	}
}

WaveGraphMixer::~WaveGraphMixer() {
	if (singleton == this) {
		wg_accessibility *stage = wgb::a11y_stage();
		wgb::set_a11y_stage(nullptr);
		if (stage && wgb::runtime_loaded()) {
			wgapi.wg_accessibility_destroy(stage);
		}
	}
	a11y_effect.unref();
	a11y_snapshots.clear();
	snapshots.clear();
	ducks.clear();
	settings_rules.clear();
	if (singleton == this) {
		singleton = nullptr;
	}
}

WaveGraphMixer *WaveGraphMixer::get_singleton_object() {
	return singleton;
}

void WaveGraphMixer::_bind_methods() {
	// GDScript resolves the name WaveGraphMixer to the class, so scripts reach
	// the instance with WaveGraphMixer.get_singleton() (or Engine.get_singleton).
	ClassDB::bind_static_method("WaveGraphMixer", D_METHOD("get_singleton"), &WaveGraphMixer::get_singleton_object);
	ClassDB::bind_method(D_METHOD("push_snapshot", "snapshot", "fade_ms", "priority"), &WaveGraphMixer::push_snapshot, DEFVAL(250.0), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("pop_snapshot", "snapshot", "fade_ms"), &WaveGraphMixer::pop_snapshot, DEFVAL(250.0));
	ClassDB::bind_method(D_METHOD("set_snapshot_weight", "snapshot", "weight", "fade_ms"), &WaveGraphMixer::set_snapshot_weight, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("get_snapshot_weight", "snapshot"), &WaveGraphMixer::get_snapshot_weight);
	ClassDB::bind_method(D_METHOD("is_snapshot_active", "snapshot"), &WaveGraphMixer::is_snapshot_active);
	ClassDB::bind_method(D_METHOD("get_active_snapshots"), &WaveGraphMixer::get_active_snapshots);
	ClassDB::bind_method(D_METHOD("clear_snapshots", "fade_ms"), &WaveGraphMixer::clear_snapshots, DEFVAL(250.0));
	ClassDB::bind_method(D_METHOD("add_duck_rule", "rule"), &WaveGraphMixer::add_duck_rule);
	ClassDB::bind_method(D_METHOD("remove_duck_rule", "rule"), &WaveGraphMixer::remove_duck_rule);
	ClassDB::bind_method(D_METHOD("get_duck_db", "rule"), &WaveGraphMixer::get_duck_db);
	ClassDB::bind_method(D_METHOD("set_category", "category", "config"), &WaveGraphMixer::set_category);
	ClassDB::bind_method(D_METHOD("get_category", "category"), &WaveGraphMixer::get_category);
	ClassDB::bind_method(D_METHOD("set_vca", "name", "config"), &WaveGraphMixer::set_vca);
	ClassDB::bind_method(D_METHOD("remove_vca", "name"), &WaveGraphMixer::remove_vca);
	ClassDB::bind_method(D_METHOD("get_vca", "name"), &WaveGraphMixer::get_vca);
	ClassDB::bind_method(D_METHOD("get_vca_names"), &WaveGraphMixer::get_vca_names);
	ClassDB::bind_method(D_METHOD("set_vca_volume_db", "name", "volume_db", "fade_ms"), &WaveGraphMixer::set_vca_volume_db, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("get_vca_volume_db", "name"), &WaveGraphMixer::get_vca_volume_db);
	ClassDB::bind_method(D_METHOD("set_vca_mute", "name", "mute"), &WaveGraphMixer::set_vca_mute);
	ClassDB::bind_method(D_METHOD("set_lite_voices_enabled", "enabled"), &WaveGraphMixer::set_lite_voices_enabled);
	ClassDB::bind_method(D_METHOD("get_lite_voices_enabled"), &WaveGraphMixer::get_lite_voices_enabled);
	ClassDB::bind_method(D_METHOD("get_graph_lite_info", "graph"), &WaveGraphMixer::get_graph_lite_info);
	ClassDB::bind_method(D_METHOD("get_allocation_stats"), &WaveGraphMixer::get_allocation_stats);
	ClassDB::bind_method(D_METHOD("set_allocation_budget", "tag", "bytes"), &WaveGraphMixer::set_allocation_budget);
	ClassDB::bind_method(D_METHOD("get_category_voice_count", "category"), &WaveGraphMixer::get_category_voice_count);
	ClassDB::bind_method(D_METHOD("get_category_gain_db", "category"), &WaveGraphMixer::get_category_gain_db);
	ClassDB::bind_method(D_METHOD("get_voice_count"), &WaveGraphMixer::get_voice_count);
	ClassDB::bind_method(D_METHOD("get_virtual_voice_count"), &WaveGraphMixer::get_virtual_voice_count);
	ClassDB::bind_method(D_METHOD("set_virtual_threshold_db", "db"), &WaveGraphMixer::set_virtual_threshold_db);
	ClassDB::bind_method(D_METHOD("get_virtual_threshold_db"), &WaveGraphMixer::get_virtual_threshold_db);
	ClassDB::bind_method(D_METHOD("track_player", "player"), &WaveGraphMixer::track_player);
	ClassDB::bind_method(D_METHOD("untrack_player", "player"), &WaveGraphMixer::untrack_player);
	ClassDB::bind_method(D_METHOD("set_hdr_enabled", "enabled"), &WaveGraphMixer::set_hdr_enabled);
	ClassDB::bind_method(D_METHOD("get_hdr_enabled"), &WaveGraphMixer::get_hdr_enabled);
	ClassDB::bind_method(D_METHOD("set_hdr_window_db", "db"), &WaveGraphMixer::set_hdr_window_db);
	ClassDB::bind_method(D_METHOD("get_hdr_window_db"), &WaveGraphMixer::get_hdr_window_db);
	ClassDB::bind_method(D_METHOD("set_hdr_release_db_per_second", "db"), &WaveGraphMixer::set_hdr_release_db_per_second);
	ClassDB::bind_method(D_METHOD("get_hdr_release_db_per_second"), &WaveGraphMixer::get_hdr_release_db_per_second);
	ClassDB::bind_method(D_METHOD("set_hdr_ratio", "ratio"), &WaveGraphMixer::set_hdr_ratio);
	ClassDB::bind_method(D_METHOD("get_hdr_ratio"), &WaveGraphMixer::get_hdr_ratio);
	ClassDB::bind_method(D_METHOD("get_hdr_top_db"), &WaveGraphMixer::get_hdr_top_db);
	ClassDB::bind_method(D_METHOD("apply_settings", "settings"), &WaveGraphMixer::apply_settings);
	ClassDB::bind_method(D_METHOD("apply_project_settings"), &WaveGraphMixer::apply_project_settings);
	ClassDB::bind_method(D_METHOD("release_bus", "bus"), &WaveGraphMixer::release_bus);
	ClassDB::bind_method(D_METHOD("reset"), &WaveGraphMixer::reset);
	ClassDB::bind_method(D_METHOD("set_auto_update", "enabled"), &WaveGraphMixer::set_auto_update);
	ClassDB::bind_method(D_METHOD("get_auto_update"), &WaveGraphMixer::get_auto_update);
	ClassDB::bind_method(D_METHOD("update", "delta"), &WaveGraphMixer::update);
	ClassDB::bind_method(D_METHOD("get_stats"), &WaveGraphMixer::get_stats);
	ClassDB::bind_method(D_METHOD("set_accessibility_profile", "profile", "fade_ms"), &WaveGraphMixer::set_accessibility_profile, DEFVAL(250.0));
	ClassDB::bind_method(D_METHOD("get_accessibility_profile"), &WaveGraphMixer::get_accessibility_profile);
	ClassDB::bind_method(D_METHOD("set_accessibility_amount", "amount"), &WaveGraphMixer::set_accessibility_amount);
	ClassDB::bind_method(D_METHOD("get_accessibility_amount"), &WaveGraphMixer::get_accessibility_amount);
	ClassDB::bind_method(D_METHOD("set_accessibility_mono", "mono"), &WaveGraphMixer::set_accessibility_mono);
	ClassDB::bind_method(D_METHOD("get_accessibility_mono"), &WaveGraphMixer::get_accessibility_mono);
	ClassDB::bind_method(D_METHOD("set_accessibility_mono_law_db", "db"), &WaveGraphMixer::set_accessibility_mono_law_db);
	ClassDB::bind_method(D_METHOD("get_accessibility_mono_law_db"), &WaveGraphMixer::get_accessibility_mono_law_db);
	ClassDB::bind_method(D_METHOD("set_accessibility_balance", "balance"), &WaveGraphMixer::set_accessibility_balance);
	ClassDB::bind_method(D_METHOD("get_accessibility_balance"), &WaveGraphMixer::get_accessibility_balance);
	ClassDB::bind_method(D_METHOD("set_accessibility_bus", "bus"), &WaveGraphMixer::set_accessibility_bus);
	ClassDB::bind_method(D_METHOD("get_accessibility_bus"), &WaveGraphMixer::get_accessibility_bus);
	ClassDB::bind_method(D_METHOD("set_accessibility_dialogue_categories", "categories"), &WaveGraphMixer::set_accessibility_dialogue_categories);
	ClassDB::bind_method(D_METHOD("get_accessibility_dialogue_categories"), &WaveGraphMixer::get_accessibility_dialogue_categories);
	ClassDB::bind_method(D_METHOD("get_accessibility_profiles"), &WaveGraphMixer::get_accessibility_profiles);
	ClassDB::bind_method(D_METHOD("get_accessibility_snapshot", "profile"), &WaveGraphMixer::get_accessibility_snapshot);
	ClassDB::bind_method(D_METHOD("get_accessibility_params"), &WaveGraphMixer::get_accessibility_params);
	ClassDB::bind_method(D_METHOD("get_accessibility_meter"), &WaveGraphMixer::get_accessibility_meter);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_update"), "set_auto_update", "get_auto_update");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "virtual_threshold_db"), "set_virtual_threshold_db", "get_virtual_threshold_db");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "hdr_enabled"), "set_hdr_enabled", "get_hdr_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hdr_window_db"), "set_hdr_window_db", "get_hdr_window_db");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hdr_release_db_per_second"), "set_hdr_release_db_per_second", "get_hdr_release_db_per_second");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hdr_ratio"), "set_hdr_ratio", "get_hdr_ratio");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "accessibility_amount", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_accessibility_amount", "get_accessibility_amount");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "accessibility_mono"), "set_accessibility_mono", "get_accessibility_mono");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "accessibility_mono_law_db"), "set_accessibility_mono_law_db", "get_accessibility_mono_law_db");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "accessibility_balance", PROPERTY_HINT_RANGE, "-1,1,0.01"), "set_accessibility_balance", "get_accessibility_balance");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "accessibility_bus"), "set_accessibility_bus", "get_accessibility_bus");
}

// --- Frame hook ----------------------------------------------------------------

void WaveGraphMixer::_ensure_hooked() {
	if (hooked || !auto_update) {
		return;
	}
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	if (!tree) {
		return;
	}
	tree->connect("process_frame", callable_mp(this, &WaveGraphMixer::_on_process_frame));
	// Drop resource references when the game quits (before leak checks).
	if (Window *root = tree->get_root()) {
		root->connect("tree_exiting", callable_mp(this, &WaveGraphMixer::_on_tree_exiting), Object::CONNECT_ONE_SHOT);
	}
	hooked = true;
	wgb::sync_mix_rate(); // the settings came before Godot had an audio server
	last_ticks_usec = Time::get_singleton()->get_ticks_usec();
}

void WaveGraphMixer::_on_tree_exiting() {
	a11y_snapshots.clear();
	snapshots.clear();
	ducks.clear();
	settings_rules.clear();
	players.clear();
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	const Callable cb = callable_mp(this, &WaveGraphMixer::_on_process_frame);
	if (tree && tree->is_connected("process_frame", cb)) {
		tree->disconnect("process_frame", cb);
	}
	hooked = false;
}

void WaveGraphMixer::_on_process_frame() {
	if (!auto_update) {
		return;
	}
	const uint64_t now = Time::get_singleton()->get_ticks_usec();
	const float delta = std::min(0.1f, float(double(now - last_ticks_usec) * 1e-6));
	last_ticks_usec = now;
	update(delta);
}

void WaveGraphMixer::set_auto_update(bool p_enabled) {
	auto_update = p_enabled;
	if (p_enabled) {
		_ensure_hooked();
		last_ticks_usec = Time::get_singleton()->get_ticks_usec();
	}
}

// --- Snapshots -----------------------------------------------------------------

WaveGraphMixer::SnapshotEntry *WaveGraphMixer::_find(const Ref<WaveGraphMixSnapshot> &p_snapshot) {
	for (SnapshotEntry &e : snapshots) {
		if (e.snapshot == p_snapshot) {
			return &e;
		}
	}
	return nullptr;
}

void WaveGraphMixer::push_snapshot(const Ref<WaveGraphMixSnapshot> &p_snapshot, float p_fade_ms, int32_t p_priority) {
	ERR_FAIL_COND(p_snapshot.is_null());
	_ensure_hooked();
	SnapshotEntry *e = _find(p_snapshot);
	if (!e) {
		SnapshotEntry n;
		n.snapshot = p_snapshot;
		n.seq = next_seq++;
		snapshots.push_back(n);
		e = &snapshots.back();
	}
	e->priority = p_priority;
	e->fade_target = 1.0f;
	e->fade_rate = fade_rate(p_fade_ms);
}

void WaveGraphMixer::pop_snapshot(const Ref<WaveGraphMixSnapshot> &p_snapshot, float p_fade_ms) {
	SnapshotEntry *e = _find(p_snapshot);
	if (!e) {
		return;
	}
	e->fade_target = 0.0f;
	e->fade_rate = fade_rate(p_fade_ms);
	_ensure_hooked();
}

void WaveGraphMixer::set_snapshot_weight(const Ref<WaveGraphMixSnapshot> &p_snapshot, float p_weight, float p_fade_ms) {
	SnapshotEntry *e = _find(p_snapshot);
	ERR_FAIL_NULL_MSG(e, "Push the snapshot before setting its weight.");
	e->blend_target = std::max(0.0f, std::min(1.0f, p_weight));
	e->blend_rate = fade_rate(p_fade_ms);
}

float WaveGraphMixer::get_snapshot_weight(const Ref<WaveGraphMixSnapshot> &p_snapshot) const {
	for (const SnapshotEntry &e : snapshots) {
		if (e.snapshot == p_snapshot) {
			return e.weight();
		}
	}
	return 0.0f;
}

bool WaveGraphMixer::is_snapshot_active(const Ref<WaveGraphMixSnapshot> &p_snapshot) const {
	for (const SnapshotEntry &e : snapshots) {
		if (e.snapshot == p_snapshot) {
			return true;
		}
	}
	return false;
}

TypedArray<WaveGraphMixSnapshot> WaveGraphMixer::get_active_snapshots() const {
	TypedArray<WaveGraphMixSnapshot> out;
	for (const SnapshotEntry *e : _ordered()) {
		out.push_back(e->snapshot);
	}
	return out;
}

void WaveGraphMixer::clear_snapshots(float p_fade_ms) {
	for (SnapshotEntry &e : snapshots) {
		e.fade_target = 0.0f;
		e.fade_rate = fade_rate(p_fade_ms);
	}
}

std::vector<const WaveGraphMixer::SnapshotEntry *> WaveGraphMixer::_ordered() const {
	std::vector<const SnapshotEntry *> out;
	for (const SnapshotEntry &e : snapshots) {
		out.push_back(&e);
	}
	// Lowest priority first: later layers blend over earlier ones and win.
	std::stable_sort(out.begin(), out.end(), [](const SnapshotEntry *a, const SnapshotEntry *b) {
		return a->priority < b->priority || (a->priority == b->priority && a->seq < b->seq);
	});
	return out;
}

// --- Ducking -------------------------------------------------------------------

void WaveGraphMixer::add_duck_rule(const Ref<WaveGraphDuckRule> &p_rule) {
	ERR_FAIL_COND(p_rule.is_null());
	for (const DuckState &d : ducks) {
		if (d.rule == p_rule) {
			return;
		}
	}
	DuckState d;
	d.rule = p_rule;
	ducks.push_back(d);
	_ensure_hooked();
}

void WaveGraphMixer::remove_duck_rule(const Ref<WaveGraphDuckRule> &p_rule) {
	ducks.erase(std::remove_if(ducks.begin(), ducks.end(), [&](const DuckState &d) { return d.rule == p_rule; }), ducks.end());
}

float WaveGraphMixer::get_duck_db(const Ref<WaveGraphDuckRule> &p_rule) const {
	for (const DuckState &d : ducks) {
		if (d.rule == p_rule) {
			return d.envelope.current_db;
		}
	}
	return 0.0f;
}

void WaveGraphMixer::_update_ducks(float p_delta) {
	AudioServer *as = AudioServer::get_singleton();
	for (DuckState &d : ducks) {
		const WaveGraphDuckRule &r = **d.rule;
		float level_db = -200.0f;
		if (!r.get_trigger_category().is_empty()) {
			level_db = float(double(wgb::runtime_call("mix_category_level_db", wgb::args(r.get_trigger_category()))));
		} else if (!r.get_trigger_bus().is_empty()) {
			const int32_t bus = as->get_bus_index(r.get_trigger_bus());
			if (bus >= 0 && as->get_bus_channels(bus) > 0) {
				level_db = std::max(as->get_bus_peak_volume_left_db(bus, 0), as->get_bus_peak_volume_right_db(bus, 0));
			}
		}
		wgapi.wg_duck_update(&d.envelope, level_db, r.get_threshold_db(), r.get_amount_db(), r.get_attack_ms(), r.get_release_ms(), r.get_hold_ms(), p_delta);
	}
}

// --- Categories ------------------------------------------------------------------

void WaveGraphMixer::set_category(const String &p_category, const Dictionary &p_config) {
	const String error = wgb::runtime_call("mix_set_category", wgb::args(p_category, p_config));
	ERR_FAIL_COND_MSG(!error.is_empty(), error);
	_ensure_hooked();
}

Dictionary WaveGraphMixer::get_category(const String &p_category) const {
	return wgb::runtime_call("mix_get_category", wgb::args(p_category));
}

int32_t WaveGraphMixer::get_category_voice_count(const String &p_category) const {
	return wgb::runtime_call("mix_category_voice_count", wgb::args(p_category));
}

float WaveGraphMixer::get_category_gain_db(const String &p_category) const {
	return float(double(wgb::runtime_call("mix_category_gain_db", wgb::args(p_category))));
}

int32_t WaveGraphMixer::get_voice_count() const {
	return wgb::runtime_call("mix_voice_count");
}

int32_t WaveGraphMixer::get_virtual_voice_count() const {
	return wgb::runtime_call("mix_virtual_voice_count");
}

void WaveGraphMixer::set_virtual_threshold_db(float p_db) {
	wgb::runtime_call("mix_set_virtual_threshold_db", wgb::args(p_db));
}

float WaveGraphMixer::get_virtual_threshold_db() const {
	return float(double(wgb::runtime_call("mix_get_virtual_threshold_db")));
}

// --- Players ---------------------------------------------------------------------

void WaveGraphMixer::track_player(Node *p_player) {
	ERR_FAIL_NULL(p_player);
	ERR_FAIL_COND_MSG(!Object::cast_to<AudioStreamPlayer>(p_player) && !Object::cast_to<AudioStreamPlayer2D>(p_player) && !Object::cast_to<AudioStreamPlayer3D>(p_player), "track_player() takes an AudioStreamPlayer, AudioStreamPlayer2D or AudioStreamPlayer3D.");
	const uint64_t id = p_player->get_instance_id();
	for (const PlayerRef &r : players) {
		if (r.id == id) {
			return;
		}
	}
	players.push_back({ id });
	_ensure_hooked();
}

void WaveGraphMixer::untrack_player(Node *p_player) {
	if (!p_player) {
		return;
	}
	const uint64_t id = p_player->get_instance_id();
	players.erase(std::remove_if(players.begin(), players.end(), [&](const PlayerRef &r) { return r.id == id; }), players.end());
}

void WaveGraphMixer::_update_players() {
	AudioServer *as = AudioServer::get_singleton();
	for (size_t i = 0; i < players.size();) {
		Object *o = ObjectDB::get_instance(players[i].id);
		if (!o) {
			players.erase(players.begin() + int64_t(i));
			continue;
		}
		i++;
		Ref<AudioStreamPlayback> pb;
		StringName bus;
		float volume_db = 0.0f;
		float attenuation = 1.0f;
		float distance = 0.0f;
		if (AudioStreamPlayer *p = Object::cast_to<AudioStreamPlayer>(o)) {
			if (!p->has_stream_playback()) {
				continue;
			}
			pb = p->get_stream_playback();
			bus = p->get_bus();
			volume_db = p->get_volume_db();
		} else if (AudioStreamPlayer2D *p2 = Object::cast_to<AudioStreamPlayer2D>(o)) {
			if (!p2->has_stream_playback() || !p2->is_inside_tree()) {
				continue;
			}
			pb = p2->get_stream_playback();
			bus = p2->get_bus();
			volume_db = p2->get_volume_db();
			Viewport *vp = p2->get_viewport();
			Vector2 listener;
			if (Camera2D *cam = vp ? vp->get_camera_2d() : nullptr) {
				listener = cam->get_screen_center_position();
			} else if (vp) {
				listener = vp->get_canvas_transform().affine_inverse().xform(vp->get_visible_rect().get_center());
			}
			distance = p2->get_global_position().distance_to(listener);
			const float max_d = p2->get_max_distance();
			attenuation = distance >= max_d ? 0.0f : std::pow(std::max(0.0f, 1.0f - distance / max_d), p2->get_attenuation());
		} else if (AudioStreamPlayer3D *p3 = Object::cast_to<AudioStreamPlayer3D>(o)) {
			if (!p3->has_stream_playback() || !p3->is_inside_tree()) {
				continue;
			}
			pb = p3->get_stream_playback();
			bus = p3->get_bus();
			volume_db = p3->get_volume_db();
			Viewport *vp = p3->get_viewport();
			Camera3D *cam = vp ? vp->get_camera_3d() : nullptr;
			if (cam) {
				distance = p3->get_global_position().distance_to(cam->get_global_position());
				const float unit = std::max(0.001f, p3->get_unit_size());
				float att_db = 0.0f;
				switch (p3->get_attenuation_model()) {
					case AudioStreamPlayer3D::ATTENUATION_INVERSE_DISTANCE:
						att_db = lin_to_db(1.0f / (distance / unit + 1e-5f));
						break;
					case AudioStreamPlayer3D::ATTENUATION_INVERSE_SQUARE_DISTANCE: {
						const float d = distance / unit;
						att_db = lin_to_db(1.0f / (d * d + 1e-5f));
					} break;
					case AudioStreamPlayer3D::ATTENUATION_LOGARITHMIC:
						att_db = -20.0f * std::log(distance / unit + 1e-5f);
						break;
					default:
						break;
				}
				att_db = std::min(att_db + volume_db, p3->get_max_db()) - volume_db;
				attenuation = db_to_lin(att_db);
				const float max_d = p3->get_max_distance();
				if (max_d > 0.0f && distance > max_d) {
					attenuation = 0.0f;
				}
			}
		}
		Ref<WaveGraphPlayback> wpb = pb;
		if (wpb.is_null()) {
			continue;
		}
		float bus_gain = 1.0f;
		const int32_t bus_index = as->get_bus_index(bus);
		if (bus_index >= 0) {
			bus_gain = as->is_bus_mute(bus_index) ? 0.0f : db_to_lin(as->get_bus_volume_db(bus_index));
		}
		wpb->set_audibility(db_to_lin(volume_db) * bus_gain * attenuation);
		wpb->set_listener_distance(distance);
	}
}

// --- HDR -------------------------------------------------------------------------

void WaveGraphMixer::set_hdr_enabled(bool p_enabled) {
	hdr_enabled = p_enabled;
	if (!p_enabled) {
		wgapi.wg_hdr_reset(wgb::rt());
		hdr_top_db = -200.0f;
	} else {
		_ensure_hooked();
	}
}

void WaveGraphMixer::_update_hdr(float p_delta) {
	if (!hdr_enabled) {
		return;
	}
	hdr_top_db = wgapi.wg_hdr_update(wgb::rt(), hdr_window_db, hdr_ratio, hdr_release_db_per_second, p_delta);
}

// --- Buses -----------------------------------------------------------------------

void WaveGraphMixer::_apply_buses() {
	AudioServer *as = AudioServer::get_singleton();
	const std::vector<const SnapshotEntry *> order = _ordered();

	// Buses named by an active snapshot or duck rule come under control.
	for (const SnapshotEntry *e : order) {
		const Array names = e->snapshot->get_buses().keys();
		for (int64_t i = 0; i < names.size(); i++) {
			buses[String(names[i])];
		}
	}
	std::map<String, float> duck_db;
	for (const DuckState &d : ducks) {
		const PackedStringArray targets = d.rule->get_target_buses();
		for (const String &b : targets) {
			buses[b];
			duck_db[b] += d.envelope.current_db;
		}
	}

	// VCA buses come under control too (their level is the VCA's offset on top).
	for (const auto &kv : vcas) {
		for (const String &b : kv.second.buses) {
			buses[b];
		}
	}

	std::vector<String> vanished;
	for (auto &kv : buses) {
		const int32_t idx = as->get_bus_index(kv.first);
		if (idx < 0) {
			if (kv.second.has_written) {
				vanished.push_back(kv.first);
			}
			continue;
		}
		BusState &st = kv.second;
		st.index = idx;
		// Someone else changed the bus since we wrote it: that's the new base.
		const float cur_db = as->get_bus_volume_db(idx);
		const bool cur_mute = as->is_bus_mute(idx);
		if (!st.has_written || std::fabs(cur_db - st.written_db) > 0.001f) {
			st.base_db = cur_db;
		}
		if (!st.has_written || cur_mute != st.written_mute) {
			st.base_mute = cur_mute;
		}

		// Volume and mute: the shared blend (mix_runtime), from the bus's own values.
		std::vector<wg_snapshot_level> layers;
		layers.reserve(order.size());
		for (const SnapshotEntry *e : order) {
			const Dictionary bd = e->snapshot->get_buses().get(kv.first, Dictionary());
			wg_snapshot_level l = {};
			l.weight = e->weight();
			l.has_volume = bd.has("volume_db") ? 1 : 0;
			l.volume_db = l.has_volume ? float(double(bd["volume_db"])) : 0.0f;
			l.has_mute = bd.has("mute") ? 1 : 0;
			l.mute = (l.has_mute && bool(bd["mute"])) ? 1 : 0;
			layers.push_back(l);
		}
		auto dit = duck_db.find(kv.first);
		float volume = st.base_db;
		int32_t blended_mute = st.base_mute ? 1 : 0;
		wgapi.wg_mix_blend_bus_level(st.base_db, st.base_mute ? 1 : 0, layers.data(), int32_t(layers.size()), dit != duck_db.end() ? 1 : 0, dit != duck_db.end() ? dit->second : 0.0f, &volume, &blended_mute);
		int32_t vca_mute = 0;
		const float vca_db = vcas.empty() ? 0.0f : wgapi.wg_vca_bus_offset_db(kv.first.utf8().get_data(), &vca_mute);
		volume += vca_db; // 0 when no VCA has the bus: the level is untouched
		const bool out_mute = blended_mute != 0 || vca_mute != 0;
		if (!st.has_written || volume != cur_db) {
			as->set_bus_volume_db(idx, volume);
		}
		if (!st.has_written || out_mute != cur_mute) {
			as->set_bus_mute(idx, out_mute);
		}
		st.written_db = as->get_bus_volume_db(idx);
		st.written_mute = out_mute;
		st.has_written = true;

		// Effects: enables and numeric parameters.
		for (const SnapshotEntry *e : order) {
			const Dictionary bd = e->snapshot->get_buses().get(kv.first, Dictionary());
			const Dictionary effects = bd.get("effects", Dictionary());
			const Array keys = effects.keys();
			for (int64_t k = 0; k < keys.size(); k++) {
				const int32_t fx = int32_t(keys[k]);
				const Dictionary ed = effects[keys[k]];
				const Array params = ed.keys();
				for (int64_t p = 0; p < params.size(); p++) {
					const String name = params[p];
					if (name == "enabled") {
						st.enabled[fx];
					} else {
						st.params[{ fx, name }];
					}
				}
			}
		}
		const int32_t effect_count = as->get_bus_effect_count(idx);
		for (auto &en : st.enabled) {
			if (en.first < 0 || en.first >= effect_count) {
				continue;
			}
			const double cur = as->is_bus_effect_enabled(idx, en.first) ? 1.0 : 0.0;
			if (!en.second.has_written || cur != en.second.written) {
				en.second.base = cur;
			}
			double v = en.second.base;
			for (const SnapshotEntry *e : order) {
				const float w = e->weight();
				const Dictionary ed = Dictionary(Dictionary(e->snapshot->get_buses().get(kv.first, Dictionary())).get("effects", Dictionary())).get(en.first, Dictionary());
				if (w > 0.0f && ed.has("enabled")) {
					v += ((bool(ed["enabled"]) ? 1.0 : 0.0) - v) * double(w);
				}
			}
			const double out = v > 0.5 ? 1.0 : 0.0;
			if (out != cur) {
				as->set_bus_effect_enabled(idx, en.first, out > 0.5);
			}
			en.second.written = out;
			en.second.has_written = true;
		}
		for (auto &pr : st.params) {
			const int32_t fx = pr.first.first;
			const String &name = pr.first.second;
			if (fx < 0 || fx >= effect_count) {
				continue;
			}
			Ref<AudioEffect> effect = as->get_bus_effect(idx, fx);
			if (effect.is_null()) {
				continue;
			}
			const Variant cur_v = effect->get(name);
			if (cur_v.get_type() != Variant::FLOAT && cur_v.get_type() != Variant::INT) {
				continue;
			}
			const double cur = double(cur_v);
			if (!pr.second.has_written || std::fabs(cur - pr.second.written) > 1e-6 * std::max(1.0, std::fabs(cur))) {
				pr.second.base = cur;
			}
			double v = pr.second.base;
			for (const SnapshotEntry *e : order) {
				const float w = e->weight();
				const Dictionary ed = Dictionary(Dictionary(e->snapshot->get_buses().get(kv.first, Dictionary())).get("effects", Dictionary())).get(fx, Dictionary());
				if (w > 0.0f && ed.has(name)) {
					v = blend_param(name, v, double(ed[name]), double(w));
				}
			}
			if (v != cur) {
				effect->set(name, cur_v.get_type() == Variant::INT ? Variant(int64_t(std::llround(v))) : Variant(v));
			}
			pr.second.written = double(effect->get(name));
			pr.second.has_written = true;
		}
	}

	// A bus renamed (or removed) while under control: its old name no longer
	// resolves. Restore the bus through its last index when it still carries
	// exactly what we wrote (a rename), then stop controlling that name. The
	// warning comes once: the next update sees the name as never written.
	for (const String &name : vanished) {
		BusState &st = buses[name];
		const int32_t idx = st.index;
		bool restored = false;
		if (idx >= 0 && idx < as->get_bus_count() && buses.find(as->get_bus_name(idx)) == buses.end() &&
				std::fabs(as->get_bus_volume_db(idx) - st.written_db) <= 0.001f && as->is_bus_mute(idx) == st.written_mute) {
			_restore_bus(idx, st);
			restored = true;
		}
		UtilityFunctions::push_warning(String("WaveGraphMixer: bus \"") + name + String("\" was renamed or removed while a snapshot or duck rule controlled it; ") +
				(restored ? String("restored \"") + as->get_bus_name(idx) + String("\" to its own levels.") : String("it is no longer controlled.")) +
				String(" Update the snapshot or rule to the new name."));
		buses.erase(name);
	}
}

void WaveGraphMixer::_restore_bus(int32_t p_index, BusState &p_state) {
	AudioServer *as = AudioServer::get_singleton();
	as->set_bus_volume_db(p_index, p_state.base_db);
	as->set_bus_mute(p_index, p_state.base_mute);
	const int32_t count = as->get_bus_effect_count(p_index);
	for (auto &en : p_state.enabled) {
		if (en.first >= 0 && en.first < count && en.second.has_written) {
			as->set_bus_effect_enabled(p_index, en.first, en.second.base > 0.5);
		}
	}
	for (auto &pr : p_state.params) {
		if (pr.first.first >= 0 && pr.first.first < count && pr.second.has_written) {
			Ref<AudioEffect> effect = as->get_bus_effect(p_index, pr.first.first);
			if (effect.is_valid()) {
				const Variant cur = effect->get(pr.first.second);
				effect->set(pr.first.second, cur.get_type() == Variant::INT ? Variant(int64_t(std::llround(pr.second.base))) : Variant(pr.second.base));
			}
		}
	}
}

void WaveGraphMixer::release_bus(const String &p_bus) {
	auto it = buses.find(p_bus);
	if (it == buses.end()) {
		return;
	}
	const int32_t idx = AudioServer::get_singleton()->get_bus_index(p_bus);
	if (idx >= 0 && it->second.has_written) {
		_restore_bus(idx, it->second);
	}
	buses.erase(it);
}

void WaveGraphMixer::reset() {
	snapshots.clear();
	ducks.clear();
	players.clear();
	std::vector<String> names;
	for (const auto &kv : buses) {
		names.push_back(kv.first);
	}
	for (const String &n : names) {
		release_bus(n);
	}
	set_hdr_enabled(false);
	settings_rules.clear();
	vcas.clear();
	if (wgb::runtime_loaded()) {
		wgapi.wg_vca_clear();
	}
	wgb::runtime_call("mix_reset_categories");
	_a11y_detach();
	a11y_layers.clear();
	a11y_profile = String();
	a11y_amount = 1.0f;
	a11y_mono = false;
	a11y_mono_law_db = -3.0f;
	a11y_balance = 0.0f;
}

// --- VCAs ----------------------------------------------------------------------

void WaveGraphMixer::_push_vca(const String &p_name, const VcaState &p_state) {
	Dictionary cfg;
	Array b, c;
	for (const String &s : p_state.buses) {
		b.push_back(s);
	}
	for (const String &s : p_state.categories) {
		c.push_back(s);
	}
	cfg["buses"] = b;
	cfg["categories"] = c;
	cfg["volume_db"] = p_state.applied_db < 1e8f ? p_state.applied_db : p_state.level_db;
	cfg["mute"] = p_state.mute;
	if (wgb::runtime_loaded()) {
		wgapi.wg_vca_set(p_name.utf8().get_data(), JSON::stringify(cfg).utf8().get_data());
	}
}

void WaveGraphMixer::set_vca(const String &p_name, const Dictionary &p_config) {
	ERR_FAIL_COND_MSG(p_name.is_empty(), "A VCA needs a name.");
	VcaState &st = vcas[p_name];
	st.buses = PackedStringArray(p_config.get("buses", PackedStringArray()));
	st.categories = PackedStringArray(p_config.get("categories", PackedStringArray()));
	st.base_db = float(double(p_config.get("volume_db", 0.0)));
	st.level_db = st.base_db;
	st.fade_rate = 0.0f;
	st.mute = bool(p_config.get("mute", false));
	st.applied_db = 1e9f;
	_push_vca(p_name, st);
	_update_vcas(0.0f);
	_ensure_hooked();
}

void WaveGraphMixer::remove_vca(const String &p_name) {
	vcas.erase(p_name);
	if (wgb::runtime_loaded()) {
		wgapi.wg_vca_remove(p_name.utf8().get_data());
	}
}

Dictionary WaveGraphMixer::get_vca(const String &p_name) const {
	Dictionary d;
	auto it = vcas.find(p_name);
	if (it == vcas.end()) {
		return d;
	}
	d["buses"] = it->second.buses;
	d["categories"] = it->second.categories;
	d["volume_db"] = it->second.base_db;
	d["mute"] = it->second.mute;
	return d;
}

PackedStringArray WaveGraphMixer::get_vca_names() const {
	PackedStringArray out;
	for (const auto &kv : vcas) {
		out.push_back(kv.first);
	}
	return out;
}

void WaveGraphMixer::set_vca_volume_db(const String &p_name, float p_db, float p_fade_ms) {
	auto it = vcas.find(p_name);
	ERR_FAIL_COND_MSG(it == vcas.end(), String("No VCA named ") + p_name + ".");
	VcaState &st = it->second;
	st.base_db = p_db;
	st.fade_rate = p_fade_ms > 0.0f ? std::fabs(p_db - st.level_db) * 1000.0f / p_fade_ms : 0.0f;
	if (st.fade_rate <= 0.0f) {
		st.level_db = p_db;
	}
	_update_vcas(0.0f);
	_ensure_hooked();
}

float WaveGraphMixer::get_vca_volume_db(const String &p_name) const {
	auto it = vcas.find(p_name);
	if (it == vcas.end()) {
		return 0.0f;
	}
	return wgb::runtime_loaded() ? wgapi.wg_vca_get_volume_db(p_name.utf8().get_data()) : it->second.level_db;
}

void WaveGraphMixer::set_vca_mute(const String &p_name, bool p_mute) {
	auto it = vcas.find(p_name);
	ERR_FAIL_COND_MSG(it == vcas.end(), String("No VCA named ") + p_name + ".");
	it->second.mute = p_mute;
	_update_vcas(0.0f);
}

void WaveGraphMixer::_update_vcas(float p_delta) {
	if (!wgb::runtime_loaded()) {
		return;
	}
	const std::vector<const SnapshotEntry *> order = _ordered();
	for (auto &kv : vcas) {
		VcaState &st = kv.second;
		st.level_db = approach(st.level_db, st.base_db, st.fade_rate, p_delta);
		// The base level, blended with the snapshots that name this VCA
		// (the bus blend: same weights, same order).
		std::vector<wg_snapshot_level> layers;
		layers.reserve(order.size());
		for (const SnapshotEntry *e : order) {
			const Dictionary vd = e->snapshot->get_vcas().get(kv.first, Dictionary());
			wg_snapshot_level l = {};
			l.weight = e->weight();
			l.has_volume = vd.has("volume_db") ? 1 : 0;
			l.volume_db = l.has_volume ? float(double(vd["volume_db"])) : 0.0f;
			layers.push_back(l);
		}
		float volume = st.level_db;
		int32_t mute = 0;
		wgapi.wg_mix_blend_bus_level(st.level_db, 0, layers.data(), int32_t(layers.size()), 0, 0.0f, &volume, &mute);
		if (volume != st.applied_db || st.mute != st.applied_mute) {
			if (st.applied_db > 1e8f) {
				st.applied_db = volume;
				_push_vca(kv.first, st);
			}
			wgapi.wg_vca_set_volume_db(kv.first.utf8().get_data(), volume);
			wgapi.wg_vca_set_mute(kv.first.utf8().get_data(), st.mute ? 1 : 0);
			st.applied_db = volume;
			st.applied_mute = st.mute;
		}
	}
}

void WaveGraphMixer::set_lite_voices_enabled(bool p_enabled) {
	if (wgb::runtime_loaded()) {
		wgapi.wg_lite_voices_set_enabled(p_enabled ? 1 : 0);
	}
}

Dictionary WaveGraphMixer::get_graph_lite_info(const Ref<WaveGraph> &p_graph) const {
	Dictionary d;
	d["lite"] = false;
	d["reason"] = String("no graph");
	if (p_graph.is_null() || !wgb::runtime_loaded() || !p_graph->get_handle()) {
		return d;
	}
	wg_text *t = wgapi.wg_text_new();
	d["lite"] = wgapi.wg_graph_lite_info(p_graph->get_handle(), t) != 0;
	d["reason"] = String::utf8(wgapi.wg_text_data(t));
	wgapi.wg_text_free(t);
	return d;
}

bool WaveGraphMixer::get_lite_voices_enabled() const {
	return wgb::runtime_loaded() && wgapi.wg_lite_voices_enabled() != 0;
}

Dictionary WaveGraphMixer::get_allocation_stats() const {
	Dictionary d;
	if (!wgb::runtime_loaded()) {
		return d;
	}
	wg_alloc_stats s = {};
	s.struct_size = sizeof(wg_alloc_stats);
	wgapi.wg_alloc_stats_get(&s);
	for (int32_t t = 0; t < WG_ALLOC_TAG_COUNT; t++) {
		Dictionary e;
		e["bytes"] = s.bytes[t];
		e["peak"] = s.peak[t];
		e["allocations"] = int64_t(s.allocations[t]);
		e["budget"] = s.budget[t];
		e["over_budget"] = int64_t(s.over_budget[t]);
		d[String(wgapi.wg_alloc_tag_name(t))] = e;
	}
	d["hooked"] = s.hooked != 0;
	d["failures"] = int64_t(s.failures);
	return d;
}

void WaveGraphMixer::set_allocation_budget(const String &p_tag, int64_t p_bytes) {
	if (!wgb::runtime_loaded()) {
		return;
	}
	for (int32_t t = 0; t < WG_ALLOC_TAG_COUNT; t++) {
		if (p_tag == String(wgapi.wg_alloc_tag_name(t))) {
			wgapi.wg_alloc_set_budget(t, p_bytes);
			return;
		}
	}
	ERR_FAIL_MSG(String("Unknown allocation tag: ") + p_tag);
}

// --- Update ----------------------------------------------------------------------

void WaveGraphMixer::update(float p_delta) {
	const float dt = std::max(0.0f, p_delta);
	for (SnapshotEntry &e : snapshots) {
		e.fade = approach(e.fade, e.fade_target, e.fade_rate, dt);
		e.blend = approach(e.blend, e.blend_target, e.blend_rate, dt);
	}
	_update_players();
	_update_ducks(dt);
	_update_hdr(dt);
	_update_vcas(dt);
	_apply_buses();
	_update_accessibility(dt);
	// Popped snapshots leave once faded out (after their last contribution).
	snapshots.erase(std::remove_if(snapshots.begin(), snapshots.end(), [](const SnapshotEntry &e) {
		return e.fade_target <= 0.0f && e.fade <= 0.0f;
	}),
			snapshots.end());
}

Dictionary WaveGraphMixer::get_stats() const {
	const Dictionary r = wgb::runtime_call("mix_stats");
	Dictionary d;
	d["voices"] = r.get("voices", 0);
	d["virtual_voices"] = r.get("virtual_voices", 0);
	d["steals"] = r.get("steals", 0);
	d["refusals"] = r.get("refusals", 0);
	d["snapshots"] = int64_t(snapshots.size());
	d["duck_rules"] = int64_t(ducks.size());
	d["hdr_top_db"] = r.get("hdr_top_db", -200.0);
	d["categories"] = r.get("categories", Dictionary());
	return d;
}

// --- Mix settings ----------------------------------------------------------------

void WaveGraphMixer::apply_settings(const Ref<WaveGraphMixSettings> &p_settings) {
	ERR_FAIL_COND(p_settings.is_null());
	// The same model Studio edits: categories and the virtual threshold go
	// into the registry through mix_runtime.
	wgb::runtime_call("mix_apply_settings", wgb::args(p_settings->get_categories(), p_settings->get_virtual_threshold_db()));

	// VCAs: the file's set replaces the current one.
	for (const String &n : get_vca_names()) {
		remove_vca(n);
	}
	const Dictionary file_vcas = p_settings->get_vcas();
	const Array vca_names = file_vcas.keys();
	for (int64_t i = 0; i < vca_names.size(); i++) {
		set_vca(String(vca_names[i]), file_vcas[vca_names[i]]);
	}

	// Accessibility: dialogue categories, then the startup profile and
	// listener settings (a game's options menu changes them later).
	set_accessibility_dialogue_categories(p_settings->get_accessibility_dialogue_categories());
	a11y_amount = std::max(0.0f, std::min(1.0f, p_settings->get_accessibility_amount()));
	a11y_mono = p_settings->get_accessibility_mono();
	a11y_mono_law_db = p_settings->get_accessibility_mono_law_db();
	a11y_balance = std::max(-1.0f, std::min(1.0f, p_settings->get_accessibility_balance()));
	set_accessibility_profile(p_settings->get_accessibility_profile(), 0.0f);

	hdr_window_db = p_settings->get_hdr_window_db();
	hdr_ratio = p_settings->get_hdr_ratio();
	hdr_release_db_per_second = p_settings->get_hdr_release_db_per_second();
	set_hdr_enabled(p_settings->get_hdr_enabled());

	for (const Ref<WaveGraphDuckRule> &r : settings_rules) {
		remove_duck_rule(r);
	}
	settings_rules.clear();
	const PackedStringArray rules = p_settings->get_duck_rules();
	for (const String &path : rules) {
		Ref<WaveGraphDuckRule> rule = ResourceLoader::get_singleton()->load(path);
		if (rule.is_null()) {
			UtilityFunctions::push_warning(String("WaveGraphMixer: the mix settings name a duck rule that doesn't load: ") + path);
			continue;
		}
		add_duck_rule(rule);
		settings_rules.push_back(rule);
	}
	_ensure_hooked();
}

bool WaveGraphMixer::apply_project_settings() {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	const String key = "wavegraph/mixing/settings";
	const String path = ps->has_setting(key) ? String(ps->get_setting(key)) : String("res://wavegraph_mix.tres");
	if (path.is_empty() || !ResourceLoader::get_singleton()->exists(path)) {
		return false;
	}
	Ref<WaveGraphMixSettings> settings = ResourceLoader::get_singleton()->load(path);
	if (settings.is_null()) {
		UtilityFunctions::push_warning(String("WaveGraphMixer: ") + path + String(" isn't a WaveGraphMixSettings resource."));
		return false;
	}
	apply_settings(settings);
	if (!hooked) {
		// At startup there is no SceneTree yet: hook the frame update once there is.
		callable_mp(this, &WaveGraphMixer::_ensure_hooked).call_deferred();
	}
	return true;
}

// --- Accessibility ---------------------------------------------------------------

namespace {

Dictionary a11y_dict(const wg_accessibility_params &p) {
	Dictionary d;
	d["low_shelf_hz"] = p.low_shelf_hz;
	d["low_shelf_db"] = p.low_shelf_db;
	d["peak1_hz"] = p.peak1_hz;
	d["peak1_db"] = p.peak1_db;
	d["peak1_q"] = p.peak1_q;
	d["peak2_hz"] = p.peak2_hz;
	d["peak2_db"] = p.peak2_db;
	d["peak2_q"] = p.peak2_q;
	d["high_shelf_hz"] = p.high_shelf_hz;
	d["high_shelf_db"] = p.high_shelf_db;
	d["comp_threshold_db"] = p.comp_threshold_db;
	d["comp_ratio"] = p.comp_ratio;
	d["comp_attack_ms"] = p.comp_attack_ms;
	d["comp_release_ms"] = p.comp_release_ms;
	d["comp_makeup_db"] = p.comp_makeup_db;
	d["limiter"] = p.limiter;
	d["limiter_ceiling_db"] = p.limiter_ceiling_db;
	d["dialogue_db"] = p.dialogue_db;
	d["others_db"] = p.others_db;
	d["mono"] = p.mono;
	d["mono_law_db"] = p.mono_law_db;
	d["balance"] = p.balance;
	return d;
}

// "" and "off" are the same: nothing.
int32_t a11y_find(const String &p_profile) {
	if (p_profile.is_empty()) {
		return 0;
	}
	return wgapi.wg_accessibility_profile_find(p_profile.utf8().get_data());
}

} // namespace

void WaveGraphMixer::set_accessibility_profile(const String &p_profile, float p_fade_ms) {
	const int32_t id = a11y_find(p_profile);
	ERR_FAIL_COND_MSG(id < 0, String("Unknown accessibility profile: ") + p_profile + String(" (see get_accessibility_profiles())."));
	a11y_profile = id == 0 ? String() : String(wgapi.wg_accessibility_profile_id(id));
	const float rate = fade_rate(p_fade_ms);
	bool found = false;
	for (A11yLayer &l : a11y_layers) {
		if (l.profile == id && id != 0) {
			l.fade_target = 1.0f;
			l.fade_rate = rate;
			found = true;
		} else {
			l.fade_target = 0.0f;
			l.fade_rate = rate;
		}
	}
	if (!found && id != 0) {
		A11yLayer l;
		l.profile = id;
		l.fade = 0.0f;
		l.fade_target = 1.0f;
		l.fade_rate = rate;
		a11y_layers.push_back(l);
	}
	_ensure_hooked();
}

void WaveGraphMixer::set_accessibility_amount(float p_amount) {
	a11y_amount = std::max(0.0f, std::min(1.0f, p_amount));
	_ensure_hooked();
}

void WaveGraphMixer::set_accessibility_mono(bool p_mono) {
	a11y_mono = p_mono;
	_ensure_hooked();
}

void WaveGraphMixer::set_accessibility_mono_law_db(float p_db) {
	a11y_mono_law_db = std::max(-6.0f, std::min(0.0f, p_db));
}

void WaveGraphMixer::set_accessibility_balance(float p_balance) {
	a11y_balance = std::max(-1.0f, std::min(1.0f, p_balance));
	_ensure_hooked();
}

void WaveGraphMixer::set_accessibility_bus(const String &p_bus) {
	if (p_bus == a11y_bus) {
		return;
	}
	const bool was = a11y_active;
	_a11y_detach();
	a11y_bus = p_bus;
	if (was) {
		_a11y_attach();
	}
}

void WaveGraphMixer::set_accessibility_dialogue_categories(const PackedStringArray &p_names) {
	Array a;
	for (const String &s : p_names) {
		if (!s.is_empty()) {
			a.push_back(s);
		}
	}
	if (a.is_empty()) {
		a.push_back(String("dialogue"));
	}
	wgapi.wg_accessibility_set_dialogue_categories(wgb::encode(a).c_str());
}

PackedStringArray WaveGraphMixer::get_accessibility_dialogue_categories() const {
	wgb::Text t;
	wgapi.wg_accessibility_dialogue_categories(t.get());
	return PackedStringArray(Array(wgb::decode(t.c_str())));
}

Array WaveGraphMixer::get_accessibility_profiles() const {
	wgb::Text t;
	wgapi.wg_accessibility_profiles(t.get());
	return wgb::decode(t.c_str());
}

Ref<WaveGraphMixSnapshot> WaveGraphMixer::get_accessibility_snapshot(const String &p_profile) {
	const int32_t id = a11y_find(p_profile);
	ERR_FAIL_COND_V_MSG(id < 0, Ref<WaveGraphMixSnapshot>(), String("Unknown accessibility profile: ") + p_profile);
	const String key = String(wgapi.wg_accessibility_profile_id(id));
	auto it = a11y_snapshots.find(key);
	if (it != a11y_snapshots.end()) {
		return it->second;
	}
	Ref<WaveGraphMixSnapshot> s;
	s.instantiate();
	s->set_accessibility_profile(id == 0 ? String() : key);
	s->set_name(String(wgapi.wg_accessibility_profile_name(id)));
	a11y_snapshots[key] = s;
	return s;
}

Dictionary WaveGraphMixer::get_accessibility_params() const {
	Dictionary d = a11y_dict(a11y_params);
	d["active"] = a11y_active;
	return d;
}

Dictionary WaveGraphMixer::get_accessibility_meter() const {
	wg_accessibility_meter m = {};
	m.struct_size = sizeof(m);
	wg_accessibility *stage = wgb::a11y_stage();
	if (stage) {
		wgapi.wg_accessibility_meter_get(stage, &m);
	}
	Dictionary d;
	d["correlation"] = m.correlation;
	d["fold_db"] = m.fold_db;
	d["input_db"] = stage ? m.input_db : -200.0f;
	d["input_peak_db"] = stage ? m.input_peak_db : -200.0f;
	d["output_peak_db"] = stage ? m.output_peak_db : -200.0f;
	d["gain_reduction_db"] = m.gain_reduction_db;
	d["transition"] = stage ? m.transition : 1.0f;
	d["active"] = a11y_active;
	return d;
}

void WaveGraphMixer::_a11y_attach() {
	AudioServer *as = AudioServer::get_singleton();
	if (!wgb::a11y_stage()) {
		wgb::set_a11y_stage(wgapi.wg_accessibility_create(as ? double(as->get_mix_rate()) : 48000.0));
	}
	const int32_t bus = as ? as->get_bus_index(a11y_bus) : -1;
	if (bus < 0) {
		UtilityFunctions::push_warning(String("WaveGraphMixer: accessibility bus not found: ") + a11y_bus);
		return;
	}
	if (a11y_effect.is_null()) {
		Ref<AudioEffectWaveGraphAccessibility> fx;
		fx.instantiate();
		a11y_effect = fx;
	}
	for (int32_t i = 0; i < as->get_bus_effect_count(bus); i++) {
		if (Ref<Resource>(as->get_bus_effect(bus, i)) == a11y_effect) {
			a11y_active = true;
			return;
		}
	}
	as->add_bus_effect(bus, a11y_effect, -1);
	a11y_active = true;
}

void WaveGraphMixer::_a11y_detach() {
	AudioServer *as = AudioServer::get_singleton();
	if (as && a11y_effect.is_valid()) {
		for (int32_t b = 0; b < as->get_bus_count(); b++) {
			for (int32_t i = as->get_bus_effect_count(b) - 1; i >= 0; i--) {
				if (Ref<Resource>(as->get_bus_effect(b, i)) == a11y_effect) {
					as->remove_bus_effect(b, i);
				}
			}
		}
	}
	if (a11y_categories_on && wgb::runtime_loaded()) {
		wgapi.wg_accessibility_clear_categories();
	}
	a11y_categories_on = false;
	a11y_active = false;
	if (wg_accessibility *stage = wgb::a11y_stage()) {
		wgapi.wg_accessibility_reset(stage); // nothing carries over to the next attach
	}
}

void WaveGraphMixer::_update_accessibility(float p_delta) {
	for (A11yLayer &l : a11y_layers) {
		l.fade = approach(l.fade, l.fade_target, l.fade_rate, p_delta);
	}
	a11y_layers.erase(std::remove_if(a11y_layers.begin(), a11y_layers.end(), [](const A11yLayer &l) {
		return l.fade_target <= 0.0f && l.fade <= 0.0f;
	}),
			a11y_layers.end());

	// Layers: snapshots that name a profile (lowest priority first), then the
	// player's choice on top.
	std::vector<int32_t> profiles;
	std::vector<float> weights;
	for (const SnapshotEntry *e : _ordered()) {
		const String name = e->snapshot.is_valid() ? e->snapshot->get_accessibility_profile() : String();
		const int32_t id = a11y_find(name);
		if (id > 0 && e->weight() > 0.0f) {
			profiles.push_back(id);
			weights.push_back(e->weight());
		}
	}
	for (const A11yLayer &l : a11y_layers) {
		if (l.fade > 0.0f) {
			profiles.push_back(l.profile);
			weights.push_back(l.fade * a11y_amount);
		}
	}
	wg_accessibility_params base = {};
	base.struct_size = sizeof(base);
	wgapi.wg_accessibility_default_params(&base);
	base.mono = a11y_mono ? 1.0f : 0.0f;
	base.mono_law_db = a11y_mono_law_db;
	base.balance = a11y_balance;
	wg_accessibility_params p = {};
	p.struct_size = sizeof(p);
	wgapi.wg_accessibility_blend(&base, profiles.empty() ? nullptr : profiles.data(), weights.empty() ? nullptr : weights.data(), int32_t(profiles.size()), &p);
	a11y_params = p;

	const bool wanted = !profiles.empty() || a11y_mono || a11y_balance != 0.0f;
	if (!a11y_active && !wanted) {
		return; // never used: no stage, no effect, buses untouched
	}
	if (!a11y_active) {
		_a11y_attach();
	}
	if (wg_accessibility *stage = wgb::a11y_stage()) {
		// The layers fade per frame; the stage smooths each frame's step.
		wgapi.wg_accessibility_set(stage, &p, 50.0f);
	}
	if (p.dialogue_db != 0.0f || p.others_db != 0.0f || a11y_categories_on) {
		wgapi.wg_accessibility_apply_categories(p.dialogue_db, p.others_db);
		a11y_categories_on = p.dialogue_db != 0.0f || p.others_db != 0.0f;
	}
}
