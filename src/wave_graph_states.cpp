// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — global states, switch groups and global parameters.

#include "wave_graph_states.h"

#include "live_link.h"
#include "wave_graph.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

using namespace godot;

namespace {

const char *SETTING_DEFINITIONS = "wavegraph/states/definitions";
const char *DEFAULT_DEFINITIONS = "res://wavegraph_states.json";

Dictionary dict_at(const Dictionary &p_d, const char *p_key) {
	const Variant v = p_d.get(p_key, Dictionary());
	return v.get_type() == Variant::DICTIONARY ? Dictionary(v) : Dictionary();
}

} // namespace

WaveGraphStates *WaveGraphStates::singleton = nullptr;

void WaveGraphStates::create_singleton() {
	if (singleton) {
		return;
	}
	singleton = memnew(WaveGraphStates);
	Engine::get_singleton()->register_singleton("WaveGraphStates", singleton);
	// The project's definitions, when the file exists (a game may use states without one).
	ProjectSettings *ps = ProjectSettings::get_singleton();
	const String path = ps && ps->has_setting(SETTING_DEFINITIONS) ? String(ps->get_setting(SETTING_DEFINITIONS)) : String(DEFAULT_DEFINITIONS);
	if (!path.is_empty() && FileAccess::file_exists(path) && singleton->load_definitions(path, true) != OK) {
		UtilityFunctions::push_error(String("WaveGraph states: ") + path + String(": ") + singleton->load_error);
	}
	singleton->seen_changes = wgapi.wg_states_changes(wgb::rt());
	singleton->last = singleton->get_snapshot();
}

void WaveGraphStates::free_singleton() {
	if (singleton) {
		Engine::get_singleton()->unregister_singleton("WaveGraphStates");
		memdelete(singleton);
		singleton = nullptr;
	}
}

void WaveGraphStates::register_settings() {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}
	if (!ps->has_setting(SETTING_DEFINITIONS)) {
		ps->set_setting(SETTING_DEFINITIONS, DEFAULT_DEFINITIONS);
	}
	ps->set_initial_value(SETTING_DEFINITIONS, DEFAULT_DEFINITIONS);
	Dictionary info;
	info["name"] = SETTING_DEFINITIONS;
	info["type"] = Variant::STRING;
	info["hint"] = PROPERTY_HINT_FILE;
	info["hint_string"] = "*.json";
	ps->add_property_info(info);
}

void WaveGraphStates::frame() {
	if (singleton) {
		singleton->poll();
	}
}

void WaveGraphStates::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_state", "group", "state"), &WaveGraphStates::set_state);
	ClassDB::bind_method(D_METHOD("get_state", "group"), &WaveGraphStates::get_state);
	ClassDB::bind_method(D_METHOD("set_global_parameter", "name", "value"), &WaveGraphStates::set_global_parameter);
	ClassDB::bind_method(D_METHOD("get_global_parameter", "name"), &WaveGraphStates::get_global_parameter);
	ClassDB::bind_method(D_METHOD("get_snapshot"), &WaveGraphStates::get_snapshot);
	ClassDB::bind_method(D_METHOD("get_groups"), &WaveGraphStates::get_groups);
	ClassDB::bind_method(D_METHOD("get_group_states", "group"), &WaveGraphStates::get_group_states);
	ClassDB::bind_method(D_METHOD("get_global_parameters"), &WaveGraphStates::get_global_parameters);
	ClassDB::bind_method(D_METHOD("reset"), &WaveGraphStates::reset);
	ClassDB::bind_method(D_METHOD("load_definitions", "path", "reset"), &WaveGraphStates::load_definitions, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("load_definitions_text", "text", "reset"), &WaveGraphStates::load_definitions_text, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("get_definitions_text"), &WaveGraphStates::get_definitions_text);
	ClassDB::bind_method(D_METHOD("get_loaded_path"), &WaveGraphStates::get_loaded_path);
	ClassDB::bind_method(D_METHOD("get_load_error"), &WaveGraphStates::get_load_error);
	ClassDB::bind_method(D_METHOD("poll"), &WaveGraphStates::poll);

	ADD_SIGNAL(MethodInfo("state_changed", PropertyInfo(Variant::STRING, "group"), PropertyInfo(Variant::STRING, "state"), PropertyInfo(Variant::STRING, "previous")));
	ADD_SIGNAL(MethodInfo("global_parameter_changed", PropertyInfo(Variant::STRING, "name"), PropertyInfo(Variant::FLOAT, "value")));
}

bool WaveGraphStates::set_state(const String &p_group, const String &p_state) {
	int32_t changed = 0;
	const int32_t r = wgapi.wg_state_set(wgb::rt(), p_group.utf8().get_data(), p_state.utf8().get_data(), &changed);
	ERR_FAIL_COND_V_MSG(r != WG_OK, false, String("WaveGraph: \"") + p_group + String("\" / \"") + p_state + String("\" isn't a valid state (identifiers only, at most 64 groups of 32 states)."));
	if (changed && live_link::recording()) {
		Dictionary f;
		f["group"] = p_group;
		f["value"] = p_state;
		live_link::record_event("state", f);
	}
	poll();
	return changed != 0;
}

String WaveGraphStates::get_state(const String &p_group) const {
	wgb::Text out;
	wgapi.wg_state_get(wgb::rt(), p_group.utf8().get_data(), out.get());
	return out.string();
}

void WaveGraphStates::set_global_parameter(const String &p_name, double p_value) {
	const int32_t r = wgapi.wg_global_param_set(wgb::rt(), p_name.utf8().get_data(), p_value);
	ERR_FAIL_COND_MSG(r != WG_OK, String("WaveGraph: \"") + p_name + String("\" isn't a valid global parameter (an identifier and a finite value; at most 128 parameters)."));
	if (live_link::recording()) {
		Dictionary f;
		f["name"] = p_name;
		f["value"] = p_value;
		live_link::record_event("global", f);
	}
	poll();
}

double WaveGraphStates::get_global_parameter(const String &p_name) const {
	return wgapi.wg_global_param_get(wgb::rt(), p_name.utf8().get_data(), nullptr);
}

Dictionary WaveGraphStates::get_snapshot() const {
	wgb::Text out;
	wgapi.wg_states_snapshot(wgb::rt(), out.get());
	const Variant v = wgb::decode(out.c_str());
	return v.get_type() == Variant::DICTIONARY ? Dictionary(v) : Dictionary();
}

PackedStringArray WaveGraphStates::get_groups() const {
	PackedStringArray out;
	const Array keys = dict_at(get_snapshot(), "groups").keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		out.push_back(keys[i]);
	}
	return out;
}

PackedStringArray WaveGraphStates::get_group_states(const String &p_group) const {
	const Dictionary g = dict_at(dict_at(get_snapshot(), "groups"), p_group.utf8().get_data());
	return PackedStringArray(Array(g.get("states", Array())));
}

PackedStringArray WaveGraphStates::get_global_parameters() const {
	PackedStringArray out;
	const Array keys = dict_at(get_snapshot(), "parameters").keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		out.push_back(keys[i]);
	}
	return out;
}

void WaveGraphStates::reset() {
	wgapi.wg_states_reset(wgb::rt());
	poll();
}

Error WaveGraphStates::load_definitions(const String &p_path, bool p_reset) {
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::READ);
	if (f.is_null()) {
		load_error = String("can't open ") + p_path;
		ERR_FAIL_V_MSG(ERR_FILE_CANT_OPEN, String("WaveGraph states: ") + load_error);
	}
	const Error err = load_definitions_text(f->get_as_text(), p_reset);
	if (err == OK) {
		loaded_path = p_path;
	}
	return err;
}

Error WaveGraphStates::load_definitions_text(const String &p_text, bool p_reset) {
	wgb::Text error;
	const int32_t r = wgapi.wg_states_load(wgb::rt(), p_text.utf8().get_data(), p_reset ? 1 : 0, error.get());
	if (r != WG_OK) {
		load_error = error.string(); // the caller reports it (get_load_error)
		return ERR_PARSE_ERROR;
	}
	load_error = String();
	poll();
	return OK;
}

String WaveGraphStates::get_definitions_text() const {
	wgb::Text out;
	wgapi.wg_states_save(wgb::rt(), out.get());
	return out.string();
}

void WaveGraphStates::poll() {
	const uint64_t changes = wgapi.wg_states_changes(wgb::rt());
	if (changes == seen_changes) {
		return;
	}
	seen_changes = changes;
	const Dictionary now = get_snapshot();
	const Dictionary groups = dict_at(now, "groups");
	const Dictionary old_groups = dict_at(last, "groups");
	const Dictionary params = dict_at(now, "parameters");
	const Dictionary old_params = dict_at(last, "parameters");
	last = now;
	// Collected first: a handler may change states (and poll) again.
	Array state_events, param_events;
	const Array gkeys = groups.keys();
	for (int64_t i = 0; i < gkeys.size(); i++) {
		const Dictionary g = groups[gkeys[i]];
		const Variant old_v = old_groups.get(gkeys[i], Dictionary());
		const Dictionary old = old_v.get_type() == Variant::DICTIONARY ? Dictionary(old_v) : Dictionary();
		if (int64_t(g.get("generation", 0)) != int64_t(old.get("generation", 0)) && String(g.get("state", "")) != String(old.get("state", ""))) {
			state_events.push_back(wgb::args(gkeys[i], g.get("state", ""), old.get("state", "")));
		}
	}
	const Array pkeys = params.keys();
	for (int64_t i = 0; i < pkeys.size(); i++) {
		const Dictionary p = params[pkeys[i]];
		const Variant old_v = old_params.get(pkeys[i], Dictionary());
		const Dictionary old = old_v.get_type() == Variant::DICTIONARY ? Dictionary(old_v) : Dictionary();
		if (!old.has("value") || double(p.get("value", 0.0)) != double(old.get("value", 0.0))) {
			param_events.push_back(wgb::args(pkeys[i], p.get("value", 0.0)));
		}
	}
	for (int64_t i = 0; i < state_events.size(); i++) {
		const Array e = state_events[i];
		emit_signal("state_changed", e[0], e[1], e[2]);
	}
	for (int64_t i = 0; i < param_events.size(); i++) {
		const Array e = param_events[i];
		emit_signal("global_parameter_changed", e[0], e[1]);
	}
}

// --- WaveGraph's static shortcuts ----------------------------------------------------

bool WaveGraph::set_state(const String &p_group, const String &p_state) {
	WaveGraphStates *s = WaveGraphStates::get_singleton();
	return s ? s->set_state(p_group, p_state) : false;
}

String WaveGraph::get_state(const String &p_group) {
	WaveGraphStates *s = WaveGraphStates::get_singleton();
	return s ? s->get_state(p_group) : String();
}

void WaveGraph::set_global_parameter(const String &p_name, double p_value) {
	if (WaveGraphStates *s = WaveGraphStates::get_singleton()) {
		s->set_global_parameter(p_name, p_value);
	}
}

double WaveGraph::get_global_parameter(const String &p_name) {
	WaveGraphStates *s = WaveGraphStates::get_singleton();
	return s ? s->get_global_parameter(p_name) : 0.0;
}
