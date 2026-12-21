// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — reuse: variants (graph inheritance) and node presets.
//
// A variant is a .wavegraph whose "extends" names a parent graph; it stores
// only overrides (input defaults, node settings and clip sets by node id) and
// the nodes it adds. The runtime resolves it with its parent (loaded through
// the bridge's resource loader) and follows the parent's edits. A node preset
// is named settings for one node type: factory presets ship with the runtime,
// project presets are .wgpreset files under res://wavegraph_presets/<type>/.

#include "wave_graph.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/core/class_db.hpp>

using namespace godot;

namespace {

String preset_slug(const String &p_name) {
	const String lower = p_name.strip_edges().to_lower();
	String out;
	for (int64_t i = 0; i < lower.length(); i++) {
		const char32_t c = lower[i];
		const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
		if (ok) {
			out += String::chr(c);
		} else if (!out.is_empty() && !out.ends_with("_")) {
			out += "_";
		}
	}
	while (out.ends_with("_")) {
		out = out.substr(0, out.length() - 1);
	}
	return out.is_empty() ? String("preset") : out;
}

} // namespace

bool WaveGraph::is_variant() const {
	return call_runtime("is_variant");
}

String WaveGraph::get_parent_path() const {
	return call_runtime("get_parent_path");
}

Dictionary WaveGraph::get_inheritance() const {
	return call_runtime("get_inheritance");
}

String WaveGraph::get_flattened_text() const {
	return call_runtime("get_flattened_text");
}

String WaveGraph::get_node_origin(int32_t p_id) const {
	return call_runtime("get_node_origin", wgb::args(p_id));
}

bool WaveGraph::is_overridden(int32_t p_id, const String &p_key) const {
	return call_runtime("is_overridden", wgb::args(p_id, p_key));
}

bool WaveGraph::revert_override(int32_t p_id, const String &p_key) {
	return call_runtime("revert_override", wgb::args(p_id, p_key));
}

bool WaveGraph::revert_input_override(const String &p_input, const String &p_key) {
	return call_runtime("revert_input_override", wgb::args(p_input, p_key));
}

String WaveGraph::make_variant_text() const {
	ERR_FAIL_NULL_V(handle, String());
	ERR_FAIL_COND_V_MSG(get_path().is_empty(), String(), "Save the graph first: a variant extends a graph file.");
	wgb::Text out;
	const CharString path = get_path().utf8();
	if (wgapi.wg_graph_variant_text(handle, path.get_data(), out.get()) != WG_OK) {
		return String();
	}
	return out.string();
}

Array WaveGraph::get_factory_presets(const String &p_type) {
	ERR_FAIL_COND_V(!wgb::runtime_loaded(), Array());
	wgb::Text out;
	const CharString type = p_type.utf8();
	wgapi.wg_presets_factory(type.get_data(), out.get());
	return wgb::decode(out.c_str());
}

Array WaveGraph::list_presets(const String &p_type, const String &p_dir) {
	Array out = get_factory_presets(p_type);
	PackedStringArray folders;
	if (p_type.is_empty()) {
		folders = DirAccess::get_directories_at(p_dir);
	} else {
		folders.push_back(p_type);
	}
	for (int64_t f = 0; f < folders.size(); f++) {
		const String dir = p_dir.path_join(folders[f]);
		PackedStringArray files = DirAccess::get_files_at(dir);
		files.sort();
		for (int64_t i = 0; i < files.size(); i++) {
			if (!files[i].ends_with(".wgpreset")) {
				continue;
			}
			const String path = dir.path_join(files[i]);
			const CharString text = FileAccess::get_file_as_string(path).utf8();
			wgb::Text parsed;
			if (wgapi.wg_preset_parse(text.get_data(), parsed.get()) != WG_OK) {
				continue;
			}
			Dictionary p = wgb::decode(parsed.c_str());
			if (!p_type.is_empty() && String(p.get("node_type", "")) != p_type) {
				continue;
			}
			p["path"] = path;
			out.push_back(p);
		}
	}
	return out;
}

bool WaveGraph::apply_preset(int32_t p_id, const Dictionary &p_preset) {
	return call_runtime("apply_preset", wgb::args(p_id, p_preset));
}

Dictionary WaveGraph::make_preset(int32_t p_id, const String &p_name) const {
	return call_runtime("make_preset", wgb::args(p_id, p_name));
}

Dictionary WaveGraph::preset_diff(int32_t p_id, const Dictionary &p_preset) const {
	return call_runtime("preset_diff", wgb::args(p_id, p_preset));
}

Error WaveGraph::save_preset(int32_t p_id, const String &p_name, const String &p_dir) const {
	const Dictionary preset = make_preset(p_id, p_name);
	ERR_FAIL_COND_V_MSG(preset.is_empty(), ERR_INVALID_PARAMETER, "No such node.");
	ERR_FAIL_COND_V_MSG(p_name.strip_edges().is_empty(), ERR_INVALID_PARAMETER, "A preset needs a name.");
	const String dir = p_dir.path_join(String(preset["node_type"]));
	const Error mk = DirAccess::make_dir_recursive_absolute(dir);
	ERR_FAIL_COND_V(mk != OK && mk != ERR_ALREADY_EXISTS, mk);
	Ref<FileAccess> f = FileAccess::open(dir.path_join(preset_slug(p_name) + String(".wgpreset")), FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), FileAccess::get_open_error());
	f->store_string(preset["text"]);
	return OK;
}

void WaveGraph::_bind_reuse_methods() {
	ClassDB::bind_method(D_METHOD("is_variant"), &WaveGraph::is_variant);
	ClassDB::bind_method(D_METHOD("get_parent_path"), &WaveGraph::get_parent_path);
	ClassDB::bind_method(D_METHOD("get_inheritance"), &WaveGraph::get_inheritance);
	ClassDB::bind_method(D_METHOD("get_flattened_text"), &WaveGraph::get_flattened_text);
	ClassDB::bind_method(D_METHOD("get_node_origin", "id"), &WaveGraph::get_node_origin);
	ClassDB::bind_method(D_METHOD("is_overridden", "id", "key"), &WaveGraph::is_overridden, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("revert_override", "id", "key"), &WaveGraph::revert_override, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("revert_input_override", "input", "key"), &WaveGraph::revert_input_override, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("make_variant_text"), &WaveGraph::make_variant_text);
	ClassDB::bind_static_method("WaveGraph", D_METHOD("get_factory_presets", "type"), &WaveGraph::get_factory_presets, DEFVAL(String()));
	ClassDB::bind_static_method("WaveGraph", D_METHOD("list_presets", "type", "dir"), &WaveGraph::list_presets, DEFVAL(String()), DEFVAL("res://wavegraph_presets"));
	ClassDB::bind_method(D_METHOD("apply_preset", "id", "preset"), &WaveGraph::apply_preset);
	ClassDB::bind_method(D_METHOD("make_preset", "id", "name"), &WaveGraph::make_preset);
	ClassDB::bind_method(D_METHOD("preset_diff", "id", "preset"), &WaveGraph::preset_diff);
	ClassDB::bind_method(D_METHOD("save_preset", "id", "name", "dir"), &WaveGraph::save_preset, DEFVAL("res://wavegraph_presets"));
}
