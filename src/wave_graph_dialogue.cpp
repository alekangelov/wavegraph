// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — dialogue (see wave_graph_dialogue.h).

#include "wave_graph_dialogue.h"

#include "host.h"
#include "wave_graph.h"

#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/audio_stream_player2d.hpp>
#include <godot_cpp/classes/audio_stream_player3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/node2d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <vector>

using namespace godot;

WaveGraphDialogue *WaveGraphDialogue::singleton = nullptr;

namespace {

const char *const SETTING_TABLE = "wavegraph/dialogue/table";
const char *const SETTING_BANKS = "wavegraph/dialogue/bank_pattern";
const char *const SETTING_LANGUAGE = "wavegraph/dialogue/language";

void add_setting(const char *p_name, const String &p_default, PropertyHint p_hint, const String &p_hint_string) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps->has_setting(p_name)) {
		ps->set_setting(p_name, p_default);
	}
	ps->set_initial_value(p_name, p_default);
	Dictionary info;
	info["name"] = p_name;
	info["type"] = Variant::STRING;
	info["hint"] = p_hint;
	info["hint_string"] = p_hint_string;
	ps->add_property_info(info);
}

String globalize(const String &p_path) {
	if (p_path.begins_with("res://") || p_path.begins_with("user://")) {
		return ProjectSettings::get_singleton()->globalize_path(p_path);
	}
	return p_path;
}

} // namespace

void WaveGraphDialogue::create_singleton() {
	if (singleton) {
		return;
	}
	singleton = memnew(WaveGraphDialogue);
	Engine::get_singleton()->register_singleton("WaveGraphDialogue", singleton);
	add_setting(SETTING_TABLE, "", PROPERTY_HINT_FILE, "*.wgdialogue");
	add_setting(SETTING_BANKS, "", PROPERTY_HINT_NONE, "");
	add_setting(SETTING_LANGUAGE, "", PROPERTY_HINT_NONE, "");
}

void WaveGraphDialogue::free_singleton() {
	if (singleton) {
		Engine::get_singleton()->unregister_singleton("WaveGraphDialogue");
		memdelete(singleton);
		singleton = nullptr;
	}
}

WaveGraphDialogue::~WaveGraphDialogue() {
	if (handle && wgb::runtime_loaded()) {
		wgapi.wg_dialogue_release(handle);
	}
	handle = nullptr;
}

void WaveGraphDialogue::_bind_methods() {
	ClassDB::bind_method(D_METHOD("load_table", "path"), &WaveGraphDialogue::load_table);
	ClassDB::bind_method(D_METHOD("load_table_text", "text"), &WaveGraphDialogue::load_table_text);
	ClassDB::bind_method(D_METHOD("get_table_path"), &WaveGraphDialogue::get_table_path);
	ClassDB::bind_method(D_METHOD("has_line", "id"), &WaveGraphDialogue::has_line);
	ClassDB::bind_method(D_METHOD("get_line_ids"), &WaveGraphDialogue::get_line_ids);
	ClassDB::bind_method(D_METHOD("get_line", "id"), &WaveGraphDialogue::get_line);
	ClassDB::bind_method(D_METHOD("call_table", "method", "args"), &WaveGraphDialogue::call_table, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("set_language", "language"), &WaveGraphDialogue::set_language);
	ClassDB::bind_method(D_METHOD("get_language"), &WaveGraphDialogue::get_language);
	ClassDB::bind_method(D_METHOD("get_language_chain"), &WaveGraphDialogue::get_language_chain);
	ClassDB::bind_method(D_METHOD("get_languages"), &WaveGraphDialogue::get_languages);
	ClassDB::bind_method(D_METHOD("set_bank_pattern", "pattern"), &WaveGraphDialogue::set_bank_pattern);
	ClassDB::bind_method(D_METHOD("get_bank_pattern"), &WaveGraphDialogue::get_bank_pattern);
	ClassDB::bind_method(D_METHOD("load_bank", "path"), &WaveGraphDialogue::load_bank);
	ClassDB::bind_method(D_METHOD("unload_banks", "language_or_path"), &WaveGraphDialogue::unload_banks, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("get_banks"), &WaveGraphDialogue::get_banks);
	ClassDB::bind_method(D_METHOD("set_media", "id", "language", "path"), &WaveGraphDialogue::set_media);
	ClassDB::bind_method(D_METHOD("set_media_stream", "id", "language", "stream"), &WaveGraphDialogue::set_media_stream);
	ClassDB::bind_method(D_METHOD("clear_media", "id", "language"), &WaveGraphDialogue::clear_media);
	ClassDB::bind_method(D_METHOD("resolve", "id"), &WaveGraphDialogue::resolve);
	ClassDB::bind_method(D_METHOD("post", "id", "node"), &WaveGraphDialogue::post, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("stop", "handle"), &WaveGraphDialogue::stop);
	ClassDB::bind_method(D_METHOD("stop_all"), &WaveGraphDialogue::stop_all);
	ClassDB::bind_method(D_METHOD("is_playing", "handle"), &WaveGraphDialogue::is_playing);
	ClassDB::bind_method(D_METHOD("get_playback", "handle"), &WaveGraphDialogue::get_playback);
	ClassDB::bind_method(D_METHOD("get_player", "handle"), &WaveGraphDialogue::get_player);
	ClassDB::bind_method(D_METHOD("get_line_info", "handle"), &WaveGraphDialogue::get_line_info);
	ClassDB::bind_method(D_METHOD("set_bus", "bus"), &WaveGraphDialogue::set_bus);
	ClassDB::bind_method(D_METHOD("get_bus"), &WaveGraphDialogue::get_bus);
	ClassDB::bind_method(D_METHOD("play_conversation", "id", "speakers", "fallback"), &WaveGraphDialogue::play_conversation, DEFVAL(Dictionary()), DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("stop_conversation", "handle"), &WaveGraphDialogue::stop_conversation);
	ClassDB::bind_method(D_METHOD("is_conversation_playing", "handle"), &WaveGraphDialogue::is_conversation_playing);
	ClassDB::bind_method(D_METHOD("set_variable", "name", "value"), &WaveGraphDialogue::set_variable);
	ClassDB::bind_method(D_METHOD("get_variable", "name"), &WaveGraphDialogue::get_variable);
	ClassDB::bind_method(D_METHOD("next_line", "conversation", "from"), &WaveGraphDialogue::next_line);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "bank_pattern"), "set_bank_pattern", "get_bank_pattern");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "bus"), "set_bus", "get_bus");

	ADD_SIGNAL(MethodInfo("line_started", PropertyInfo(Variant::STRING, "id"), PropertyInfo(Variant::STRING, "text")));
	ADD_SIGNAL(MethodInfo("line_finished", PropertyInfo(Variant::STRING, "id")));
	ADD_SIGNAL(MethodInfo("subtitle", PropertyInfo(Variant::STRING, "text"), PropertyInfo(Variant::FLOAT, "duration")));
	// Everything about a line that started: handle, info (speaker, language,
	// source, file, duration, cues, visemes...).
	ADD_SIGNAL(MethodInfo("line_info", PropertyInfo(Variant::INT, "handle"), PropertyInfo(Variant::DICTIONARY, "info")));
	ADD_SIGNAL(MethodInfo("conversation_line", PropertyInfo(Variant::INT, "handle"), PropertyInfo(Variant::STRING, "node"), PropertyInfo(Variant::STRING, "line")));
	ADD_SIGNAL(MethodInfo("conversation_finished", PropertyInfo(Variant::STRING, "id")));
	ADD_SIGNAL(MethodInfo("language_changed", PropertyInfo(Variant::STRING, "language")));
}

// ---------------------------------------------------------------------------
// Table

bool WaveGraphDialogue::ensure_table() {
	if (!wgb::runtime_loaded()) {
		return false;
	}
	if (!handle) {
		handle = wgapi.wg_dialogue_create(wgb::rt());
	}
	if (!table_tried && table_path.is_empty()) {
		table_tried = true;
		ProjectSettings *ps = ProjectSettings::get_singleton();
		const String path = ps->get_setting(SETTING_TABLE, "");
		const String pattern = ps->get_setting(SETTING_BANKS, "");
		if (bank_pattern.is_empty() && !pattern.is_empty()) {
			bank_pattern = pattern;
		}
		if (!path.is_empty()) {
			load_table(path);
		}
		const String lang = ps->get_setting(SETTING_LANGUAGE, "");
		if (!lang.is_empty()) {
			set_language(lang);
		} else {
			sync_banks();
		}
	}
	return handle != nullptr;
}

Error WaveGraphDialogue::load_table(const String &p_path) {
	table_tried = true;
	if (!FileAccess::file_exists(p_path)) {
		ERR_FAIL_V_MSG(ERR_FILE_NOT_FOUND, String("WaveGraphDialogue: no table at ") + p_path + String(" (exports need *.wgdialogue in the export filter)."));
	}
	const Error e = load_table_text(FileAccess::get_file_as_string(p_path));
	if (e == OK) {
		table_path = p_path;
	}
	return e;
}

Error WaveGraphDialogue::load_table_text(const String &p_text) {
	table_tried = true;
	if (!ensure_table()) {
		return ERR_UNAVAILABLE;
	}
	wgb::Text err;
	const CharString text = p_text.utf8();
	const int32_t r = wgapi.wg_dialogue_load_text(handle, text.get_data(), err.get());
	ERR_FAIL_COND_V_MSG(r != WG_OK, wgb::to_error(r), String("WaveGraphDialogue: ") + err.string());
	table_path = String();
	sync_banks();
	return OK;
}

Variant WaveGraphDialogue::call_table(const String &p_method, const Array &p_args) {
	if (!ensure_table()) {
		return Variant();
	}
	wgb::Text out;
	const std::string args = wgb::encode(p_args);
	const CharString m = p_method.utf8();
	const int32_t r = wgapi.wg_dialogue_call(handle, m.get_data(), args.c_str(), out.get());
	ERR_FAIL_COND_V_MSG(r == WG_ERR_UNKNOWN_METHOD, Variant(), String("WaveGraphDialogue: no table method ") + p_method);
	ERR_FAIL_COND_V(r != WG_OK, Variant());
	return wgb::decode(out.c_str());
}

bool WaveGraphDialogue::has_line(const String &p_id) {
	return bool(call_table("has_line", wgb::args(p_id)));
}

PackedStringArray WaveGraphDialogue::get_line_ids() {
	const Variant v = call_table("get_line_ids");
	PackedStringArray out;
	if (v.get_type() == Variant::ARRAY) {
		const Array a = v;
		for (int64_t i = 0; i < a.size(); i++) {
			out.push_back(a[i]);
		}
	} else if (v.get_type() == Variant::PACKED_STRING_ARRAY) {
		out = v;
	}
	return out;
}

Dictionary WaveGraphDialogue::get_line(const String &p_id) {
	const Variant v = call_table("get_line", wgb::args(p_id));
	return v.get_type() == Variant::DICTIONARY ? Dictionary(v) : Dictionary();
}

// ---------------------------------------------------------------------------
// Languages and banks

Error WaveGraphDialogue::set_language(const String &p_language) {
	if (!ensure_table()) {
		return ERR_UNAVAILABLE;
	}
	const CharString l = p_language.utf8();
	const int32_t r = wgapi.wg_dialogue_set_language(handle, l.get_data());
	sync_banks();
	if (r != WG_OK) {
		// Banks may have brought the language in.
		if (wgapi.wg_dialogue_set_language(handle, l.get_data()) != WG_OK) {
			UtilityFunctions::push_warning(String("WaveGraphDialogue: no lines in \"") + p_language + String("\"; lines play in ") + String(", ").join(get_language_chain()) + String("."));
		}
	}
	emit_signal("language_changed", get_language());
	return OK;
}

String WaveGraphDialogue::get_language() {
	if (!ensure_table()) {
		return String();
	}
	wgb::Text t;
	wgapi.wg_dialogue_get_language(handle, t.get());
	return t.string();
}

PackedStringArray WaveGraphDialogue::get_language_chain() {
	const Variant v = call_table("language_chain");
	PackedStringArray out;
	if (v.get_type() == Variant::ARRAY) {
		const Array a = v;
		for (int64_t i = 0; i < a.size(); i++) {
			out.push_back(a[i]);
		}
	} else if (v.get_type() == Variant::PACKED_STRING_ARRAY) {
		out = v;
	}
	return out;
}

PackedStringArray WaveGraphDialogue::get_languages() {
	const Variant v = call_table("get_languages");
	PackedStringArray out;
	if (v.get_type() == Variant::ARRAY) {
		const Array a = v;
		for (int64_t i = 0; i < a.size(); i++) {
			out.push_back(a[i]);
		}
	} else if (v.get_type() == Variant::PACKED_STRING_ARRAY) {
		out = v;
	}
	return out;
}

void WaveGraphDialogue::set_bank_pattern(const String &p_pattern) {
	bank_pattern = p_pattern;
	table_tried = table_tried || !p_pattern.is_empty();
	sync_banks();
}

// With a bank pattern, the banks of the language chain are loaded and the
// others unloaded (lines playing keep theirs until they end).
void WaveGraphDialogue::sync_banks() {
	if (bank_pattern.is_empty() || !handle) {
		return;
	}
	const PackedStringArray chain = get_language_chain();
	const Array banks = get_banks();
	PackedStringArray loaded;
	for (int64_t i = 0; i < banks.size(); i++) {
		const Dictionary b = banks[i];
		const Array langs = b.get("languages", Array());
		bool keep = false;
		for (int64_t k = 0; k < langs.size(); k++) {
			keep = keep || chain.has(String(langs[k]));
			loaded.push_back(String(langs[k]));
		}
		if (!keep) {
			unload_banks(String(b.get("path", "")));
		}
	}
	for (const String &lang : chain) {
		if (loaded.has(lang)) {
			continue;
		}
		const String path = bank_pattern.replace("{language}", lang);
		if (FileAccess::file_exists(path)) {
			load_bank(path);
		}
	}
}

Dictionary WaveGraphDialogue::load_bank(const String &p_path) {
	if (!ensure_table()) {
		return Dictionary();
	}
	wgb::sync_mix_rate();
	const CharString path = globalize(p_path).utf8();
	wgb::Text out;
	const int32_t r = wgapi.wg_dialogue_load_bank(handle, path.get_data(), out.get());
	ERR_FAIL_COND_V_MSG(r != WG_OK, Dictionary(), String("WaveGraphDialogue: can't load the bank ") + p_path + String(": ") + out.string());
	const Variant v = wgb::decode(out.c_str());
	return v.get_type() == Variant::DICTIONARY ? Dictionary(v) : Dictionary();
}

int32_t WaveGraphDialogue::unload_banks(const String &p_language_or_path) {
	if (!ensure_table()) {
		return 0;
	}
	String key = p_language_or_path;
	if (key.begins_with("res://") || key.begins_with("user://")) {
		key = globalize(key);
	}
	const CharString k = key.utf8();
	return wgapi.wg_dialogue_unload_banks(handle, k.get_data());
}

Array WaveGraphDialogue::get_banks() {
	const Variant v = call_table("get_banks");
	return v.get_type() == Variant::ARRAY ? Array(v) : Array();
}

// ---------------------------------------------------------------------------
// Late-bound media

Error WaveGraphDialogue::set_media(const String &p_id, const String &p_language, const String &p_path) {
	if (!ensure_table()) {
		return ERR_UNAVAILABLE;
	}
	if (p_path.is_empty()) {
		clear_media(p_id, p_language);
		return OK;
	}
	// Imported project audio (also inside an exported game's pack) goes
	// through Godot's decoder; anything else is a file the runtime reads.
	if (p_path.begins_with("res://") && ResourceLoader::get_singleton()->exists(p_path)) {
		Ref<AudioStream> s = ResourceLoader::get_singleton()->load(p_path);
		if (s.is_valid()) {
			return set_media_stream(p_id, p_language, s);
		}
	}
	// A raw take inside the game's pack (the export plugin packs takes that were
	// outside the project): the runtime can't open pack files, so Godot decodes it.
	if (p_path.begins_with("res://") && FileAccess::file_exists(p_path) && !FileAccess::file_exists(globalize(p_path))) {
		String error;
		Ref<AudioStream> s = wgb::load_raw_audio(p_path, error);
		ERR_FAIL_COND_V_MSG(s.is_null(), ERR_FILE_CORRUPT, String("WaveGraphDialogue: ") + p_path + String(": ") + error);
		return set_media_stream(p_id, p_language, s);
	}
	const String file = globalize(p_path);
	ERR_FAIL_COND_V_MSG(!FileAccess::file_exists(file), ERR_FILE_NOT_FOUND, String("WaveGraphDialogue: no file ") + p_path);
	const CharString id = p_id.utf8(), lang = p_language.utf8(), f = file.utf8();
	const int32_t r = wgapi.wg_dialogue_set_media(handle, id.get_data(), lang.get_data(), f.get_data());
	return r == WG_OK ? OK : wgb::to_error(r);
}

Error WaveGraphDialogue::set_media_stream(const String &p_id, const String &p_language, const Ref<AudioStream> &p_stream) {
	if (!ensure_table()) {
		return ERR_UNAVAILABLE;
	}
	if (p_stream.is_null()) {
		clear_media(p_id, p_language);
		return OK;
	}
	wgb::sync_mix_rate();
	String error;
	wg_clip *clip = wgb::prepare_clip(p_stream, wgapi.wg_runtime_get_mix_rate(wgb::rt()), error);
	ERR_FAIL_NULL_V_MSG(clip, ERR_INVALID_DATA, String("WaveGraphDialogue: ") + error);
	const CharString id = p_id.utf8(), lang = p_language.utf8();
	const int32_t r = wgapi.wg_dialogue_set_media_clip(handle, id.get_data(), lang.get_data(), clip);
	wgapi.wg_clip_release(clip); // the dialogue keeps its own reference
	return r == WG_OK ? OK : wgb::to_error(r);
}

void WaveGraphDialogue::clear_media(const String &p_id, const String &p_language) {
	if (!ensure_table()) {
		return;
	}
	const CharString id = p_id.utf8(), lang = p_language.utf8();
	wgapi.wg_dialogue_set_media(handle, id.get_data(), lang.get_data(), nullptr);
}

Dictionary WaveGraphDialogue::resolve(const String &p_id) {
	if (!ensure_table()) {
		return Dictionary();
	}
	wgb::Text out;
	const CharString id = p_id.utf8();
	if (wgapi.wg_dialogue_resolve(handle, id.get_data(), out.get()) != WG_OK) {
		return Dictionary();
	}
	const Variant v = wgb::decode(out.c_str());
	return v.get_type() == Variant::DICTIONARY ? Dictionary(v) : Dictionary();
}

// ---------------------------------------------------------------------------
// Playback

void WaveGraphDialogue::ensure_hooked() {
	if (hooked) {
		return;
	}
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	if (!tree) {
		return;
	}
	const Callable c = callable_mp(this, &WaveGraphDialogue::process_frame);
	if (!tree->is_connected("process_frame", c)) {
		tree->connect("process_frame", c);
	}
	hooked = true;
}

int64_t WaveGraphDialogue::start_line(const String &p_id, Object *p_node, const String &p_conversation, Dictionary &r_info) {
	if (!ensure_table()) {
		ERR_FAIL_V_MSG(0, "WaveGraphDialogue: the runtime isn't loaded.");
	}
	wgb::sync_mix_rate();
	Ref<WaveGraph> graph;
	graph.instantiate();
	wgb::Text info;
	const CharString id = p_id.utf8();
	wg_graph *h = wgapi.wg_dialogue_line_graph(handle, id.get_data(), static_cast<Object *>(graph.ptr()), info.get());
	if (info.string().is_empty()) {
		ERR_FAIL_V_MSG(0, String("WaveGraphDialogue: no line \"") + p_id + String("\"") + (table_path.is_empty() ? String(" (no table loaded: set wavegraph/dialogue/table or call load_table)") : String(" in ") + table_path) + String("."));
	}
	const Variant iv = wgb::decode(info.c_str());
	r_info = iv.get_type() == Variant::DICTIONARY ? Dictionary(iv) : Dictionary();
	if (!h) {
		UtilityFunctions::push_warning(String("WaveGraphDialogue: line \"") + p_id + String("\" has no audio in ") + String(", ").join(get_language_chain()) + String(" and the table's placeholder is \"none\"."));
		return 0;
	}
	graph->adopt_runtime_graph(h);

	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	Node *parent = Object::cast_to<Node>(p_node);
	if (!parent || !parent->is_inside_tree()) {
		parent = tree ? tree->get_root() : nullptr;
	}
	ERR_FAIL_NULL_V_MSG(parent, 0, "WaveGraphDialogue: no scene tree to play the line in.");
	Node *player = nullptr;
	if (Object::cast_to<Node3D>(parent)) {
		AudioStreamPlayer3D *p = memnew(AudioStreamPlayer3D);
		p->set_stream(graph);
		p->set_bus(bus);
		player = p;
	} else if (Object::cast_to<Node2D>(parent)) {
		AudioStreamPlayer2D *p = memnew(AudioStreamPlayer2D);
		p->set_stream(graph);
		p->set_bus(bus);
		player = p;
	} else {
		AudioStreamPlayer *p = memnew(AudioStreamPlayer);
		p->set_stream(graph);
		p->set_bus(bus);
		player = p;
	}
	player->set_name(String("Dialogue_") + p_id.validate_node_name());
	const int64_t hnd = next_handle++;
	player->connect("finished", callable_mp(this, &WaveGraphDialogue::on_player_finished).bind(hnd));
	parent->add_child(player);
	player->call("play");

	Playing pl;
	pl.id = p_id;
	pl.player = ObjectID(player->get_instance_id());
	pl.cues = r_info.get("cues", Array());
	pl.duration = double(r_info.get("duration", 0.0));
	pl.info = r_info;
	pl.conversation = p_conversation;
	playing[hnd] = pl;
	ensure_hooked();

	r_info["handle"] = hnd;
	emit_signal("line_started", p_id, String(r_info.get("text", "")));
	emit_signal("line_info", hnd, r_info);
	process_frame(); // the first cue (time 0) right away
	return hnd;
}

int64_t WaveGraphDialogue::post(const String &p_id, Object *p_node) {
	Dictionary info;
	return start_line(p_id, p_node, String(), info);
}

void WaveGraphDialogue::process_frame() {
	std::vector<int64_t> gone;
	for (auto &kv : playing) {
		Playing &pl = kv.second;
		Object *player = ObjectDB::get_instance(pl.player);
		if (!player) {
			gone.push_back(kv.first);
			continue;
		}
		const double pos = double(player->call("get_playback_position"));
		while (pl.next_cue < pl.cues.size()) {
			const Dictionary cue = pl.cues[pl.next_cue];
			const double t = double(cue.get("time", 0.0));
			if (t > pos + 1e-3) {
				break;
			}
			double until = pl.duration;
			if (pl.next_cue + 1 < pl.cues.size()) {
				until = double(Dictionary(pl.cues[pl.next_cue + 1]).get("time", pl.duration));
			}
			pl.next_cue++;
			emit_signal("subtitle", String(cue.get("text", "")), std::max(0.0, until - t));
		}
	}
	for (int64_t h : gone) {
		end_line(h, true);
	}
}

void WaveGraphDialogue::on_player_finished(int64_t p_handle) {
	end_line(p_handle, true);
}

void WaveGraphDialogue::end_line(int64_t p_handle, bool p_emit) {
	auto it = playing.find(p_handle);
	if (it == playing.end()) {
		return;
	}
	const Playing pl = it->second;
	playing.erase(it);
	if (Object *player = ObjectDB::get_instance(pl.player)) {
		Node *n = Object::cast_to<Node>(player);
		if (n && pl.owned) {
			n->call("stop");
			n->queue_free();
		}
	}
	if (p_emit) {
		emit_signal("line_finished", pl.id);
	}
	if (!pl.conversation.is_empty()) {
		for (auto &kv : conversations) {
			if (kv.second.line == p_handle) {
				kv.second.line = 0;
				if (p_emit) {
					conversation_advance(kv.first);
				}
				break;
			}
		}
	}
}

void WaveGraphDialogue::stop(int64_t p_handle) {
	end_line(p_handle, true);
}

void WaveGraphDialogue::stop_all() {
	std::vector<int64_t> hs;
	for (auto &kv : conversations) {
		hs.push_back(kv.first);
	}
	for (int64_t h : hs) {
		stop_conversation(h);
	}
	hs.clear();
	for (auto &kv : playing) {
		hs.push_back(kv.first);
	}
	for (int64_t h : hs) {
		end_line(h, true);
	}
}

bool WaveGraphDialogue::is_playing(int64_t p_handle) const {
	return playing.count(p_handle) != 0;
}

Object *WaveGraphDialogue::get_player(int64_t p_handle) const {
	auto it = playing.find(p_handle);
	return it == playing.end() ? nullptr : ObjectDB::get_instance(it->second.player);
}

Ref<AudioStreamPlayback> WaveGraphDialogue::get_playback(int64_t p_handle) const {
	Object *player = get_player(p_handle);
	if (!player) {
		return Ref<AudioStreamPlayback>();
	}
	return player->call("get_stream_playback");
}

Dictionary WaveGraphDialogue::get_line_info(int64_t p_handle) const {
	auto it = playing.find(p_handle);
	return it == playing.end() ? Dictionary() : it->second.info;
}

void WaveGraphDialogue::set_bus(const String &p_bus) {
	bus = p_bus.is_empty() ? String("Master") : p_bus;
}

// ---------------------------------------------------------------------------
// Conversations

Dictionary WaveGraphDialogue::next_line(const String &p_conversation, const String &p_from) {
	const Variant v = call_table("conversation_step", wgb::args(p_conversation, p_from, Dictionary()));
	return v.get_type() == Variant::DICTIONARY ? Dictionary(v) : Dictionary();
}

int64_t WaveGraphDialogue::play_conversation(const String &p_id, const Dictionary &p_speakers, Object *p_fallback) {
	if (!ensure_table()) {
		return 0;
	}
	const int64_t h = next_handle++;
	Conversation c;
	c.id = p_id;
	c.speakers = p_speakers;
	c.fallback = p_fallback ? ObjectID(p_fallback->get_instance_id()) : ObjectID();
	conversations[h] = c;
	conversation_advance(h);
	return conversations.count(h) ? h : 0;
}

void WaveGraphDialogue::conversation_advance(int64_t p_handle) {
	for (int32_t guard = 0; guard < 16; guard++) {
		auto it = conversations.find(p_handle);
		if (it == conversations.end()) {
			return;
		}
		Conversation &c = it->second;
		const Dictionary step = next_line(c.id, c.node);
		if (step.has("error")) {
			UtilityFunctions::push_warning(String("WaveGraphDialogue: ") + String(step["error"]));
		}
		if (!step.has("line")) {
			const String id = c.id;
			conversations.erase(it);
			emit_signal("conversation_finished", id);
			return;
		}
		c.node = step["node"];
		const String line = step["line"];
		const String speaker = step.get("speaker", "");
		Object *node = ObjectDB::get_instance(c.fallback);
		if (c.speakers.has(speaker)) {
			node = c.speakers[speaker];
		}
		emit_signal("conversation_line", p_handle, c.node, line);
		Dictionary info;
		const int64_t lh = start_line(line, node, c.id, info);
		it = conversations.find(p_handle);
		if (it == conversations.end()) {
			return;
		}
		if (lh != 0) {
			it->second.line = lh;
			return;
		}
		// A line that can't play is skipped.
	}
}

void WaveGraphDialogue::stop_conversation(int64_t p_handle) {
	auto it = conversations.find(p_handle);
	if (it == conversations.end()) {
		return;
	}
	const int64_t line = it->second.line;
	const String id = it->second.id;
	conversations.erase(it);
	if (line) {
		end_line(line, true);
	}
	emit_signal("conversation_finished", id);
}

bool WaveGraphDialogue::is_conversation_playing(int64_t p_handle) const {
	return conversations.count(p_handle) != 0;
}

void WaveGraphDialogue::set_variable(const String &p_name, const Variant &p_value) {
	call_table("set_variable", wgb::args(p_name, p_value));
}

Variant WaveGraphDialogue::get_variable(const String &p_name) {
	const Variant v = call_table("get_variables");
	return v.get_type() == Variant::DICTIONARY ? Dictionary(v).get(p_name, Variant()) : Variant();
}
