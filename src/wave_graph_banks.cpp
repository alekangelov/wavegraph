// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — sound banks: loading through Godot's FileAccess (so
// banks work inside an exported .pck), DLC patch banks, manifests.

#include "wave_graph.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cstring>

using namespace godot;

namespace {

// A bank file the runtime reads through Godot (res:// inside a .pck,
// user://, or a path on disk). The runtime calls read() on the loading thread
// and on its I/O thread, one call at a time, and close() once.
struct BankFile {
	Ref<FileAccess> file;
};

int32_t bank_read(void *p_user, uint64_t p_offset, void *r_dst, uint64_t p_bytes) {
	BankFile *f = static_cast<BankFile *>(p_user);
	f->file->seek(p_offset);
	const PackedByteArray b = f->file->get_buffer(int64_t(p_bytes));
	if (uint64_t(b.size()) != p_bytes) {
		return 0;
	}
	std::memcpy(r_dst, b.ptr(), size_t(p_bytes));
	return 1;
}

void bank_close(void *p_user) {
	delete static_cast<BankFile *>(p_user);
}

// Opens p_path for the runtime; false (and the reason) when it can't.
bool open_bank(const String &p_path, wg_bank_io &r_io, String &r_error) {
	Ref<FileAccess> f = FileAccess::open(p_path, FileAccess::READ);
	if (f.is_null()) {
		r_error = String("can't open the file (") + UtilityFunctions::error_string(FileAccess::get_open_error()) + ")";
		return false;
	}
	std::memset(&r_io, 0, sizeof(r_io));
	r_io.struct_size = sizeof(wg_bank_io);
	r_io.user = new BankFile{ f };
	r_io.size = f->get_length();
	r_io.read = bank_read;
	r_io.close = bank_close;
	return true;
}

String dir_of(const String &p_path) {
	const int64_t slash = p_path.rfind("/");
	return slash < 0 ? String() : p_path.substr(0, slash + 1);
}

} // namespace

Dictionary WaveGraph::load_bank(const String &p_path) {
	Dictionary graphs;
	ERR_FAIL_COND_V_MSG(!wgb::runtime_loaded(), graphs, "WaveGraph: the runtime isn't loaded.");
	// Read through Godot's FileAccess: res:// paths work inside an exported
	// .pck as well as from the project folder, and streamed clips stream from
	// the same file.
	wgb::sync_mix_rate(); // a bank is built for one mix rate: check against the real one
	wg_bank_io io;
	String why;
	ERR_FAIL_COND_V_MSG(!open_bank(p_path, io, why), graphs, String("WaveGraph: can't load the bank ") + p_path + String(": ") + why);
	wgb::Text error;
	const CharString name = p_path.utf8();
	wg_bank *bank = wgapi.wg_bank_load_io(wgb::rt(), &io, name.get_data(), error.get());
	ERR_FAIL_NULL_V_MSG(bank, graphs, String("WaveGraph: can't load the bank ") + p_path + String(": ") + error.string());
	const int32_t n = wgapi.wg_bank_graph_count(bank);
	for (int32_t i = 0; i < n; i++) {
		wgb::Text gname;
		wgapi.wg_bank_graph_name(bank, i, gname.get());
		Ref<WaveGraph> g;
		g.instantiate();
		wg_graph *h = wgapi.wg_bank_graph(bank, gname.c_str(), static_cast<Object *>(g.ptr()));
		if (!h) {
			continue;
		}
		g->_adopt(h);
		// The graph's res:// path, without taking over the resource cache: the
		// project's .wavegraph of the same name stays loadable on its own.
		g->set_path_cache(gname.string());
		graphs[gname.string()] = g;
	}
	wgapi.wg_bank_release(bank); // its graphs keep it loaded
	return graphs;
}

Dictionary WaveGraph::get_bank_info(const String &p_path) {
	ERR_FAIL_COND_V_MSG(!wgb::runtime_loaded(), Dictionary(), "WaveGraph: the runtime isn't loaded.");
	wg_bank_io io;
	String why;
	ERR_FAIL_COND_V_MSG(!open_bank(p_path, io, why), Dictionary(), String("WaveGraph: can't read the bank ") + p_path + String(": ") + why);
	wgb::Text json;
	const int32_t r = wgapi.wg_bank_describe_io(&io, json.get());
	ERR_FAIL_COND_V_MSG(r != WG_OK, Dictionary(), String("WaveGraph: can't read the bank ") + p_path + String(": ") + json.string());
	return JSON::parse_string(json.string());
}

Array WaveGraph::get_loaded_banks() {
	if (!wgb::runtime_loaded()) {
		return Array();
	}
	wgb::Text json;
	wgapi.wg_bank_list(wgb::rt(), json.get());
	return JSON::parse_string(json.string());
}

Ref<WaveGraph> WaveGraph::find_bank_graph(const String &p_name) {
	ERR_FAIL_COND_V_MSG(!wgb::runtime_loaded(), Ref<WaveGraph>(), "WaveGraph: the runtime isn't loaded.");
	Ref<WaveGraph> g;
	g.instantiate();
	const CharString name = p_name.utf8();
	wg_graph *h = wgapi.wg_bank_find_graph(wgb::rt(), name.get_data(), static_cast<Object *>(g.ptr()));
	if (!h) {
		return Ref<WaveGraph>();
	}
	g->_adopt(h);
	g->set_path_cache(p_name);
	return g;
}

Dictionary WaveGraph::load_bank_manifest(const String &p_path, bool p_verify) {
	Dictionary result;
	ERR_FAIL_COND_V_MSG(!wgb::runtime_loaded(), result, "WaveGraph: the runtime isn't loaded.");
	const Variant parsed = JSON::parse_string(FileAccess::get_file_as_string(p_path));
	ERR_FAIL_COND_V_MSG(parsed.get_type() != Variant::DICTIONARY || String(Dictionary(parsed).get("format", "")) != "wavegraph-bank-manifest", result,
			String("WaveGraph: ") + p_path + String(" isn't a bank manifest (wgtool bank manifest)."));
	const Dictionary manifest = parsed;
	const Array entries = manifest.get("banks", Array());
	const Array order = manifest.get("load_order", Array());
	const String dir = dir_of(p_path);
	Array loaded;
	PackedStringArray names;
	for (int64_t i = 0; i < order.size(); i++) {
		Dictionary entry;
		for (int64_t k = 0; k < entries.size(); k++) {
			const Dictionary e = entries[k];
			if (String(e.get("name", "")) == String(order[i])) {
				entry = e;
			}
		}
		ERR_FAIL_COND_V_MSG(entry.is_empty(), result, String("WaveGraph: the manifest's load order names ") + String(order[i]) + String(", which it doesn't list."));
		const String file = dir + String(entry.get("file", ""));
		if (p_verify) {
			// The file is the one the manifest was made from: same identity
			// and section hashes (loading checks the resident section itself).
			const Dictionary info = get_bank_info(file);
			ERR_FAIL_COND_V_MSG(info.is_empty(), result, String("WaveGraph: can't read ") + file + String(" from the manifest."));
			for (const char *key : { "name", "resident_hash", "stream_hash" }) {
				ERR_FAIL_COND_V_MSG(String(info.get(key, "")) != String(entry.get(key, "")), result,
						String("WaveGraph: ") + file + String(" doesn't match the manifest (") + String(key) + String(" differs): rebuild the manifest or ship the right file."));
			}
			ERR_FAIL_COND_V_MSG(int64_t(info.get("version", 0)) != int64_t(entry.get("version", 0)), result, String("WaveGraph: ") + file + String(" is another version than the manifest says."));
		}
		const Dictionary graphs = load_bank(file);
		ERR_FAIL_COND_V_MSG(graphs.is_empty(), result, String("WaveGraph: the manifest's bank ") + file + String(" didn't load."));
		loaded.push_back(entry.get("name", ""));
		const Array keys = graphs.keys();
		for (int64_t k = 0; k < keys.size(); k++) {
			if (!names.has(keys[k])) {
				names.push_back(keys[k]);
			}
		}
	}
	// Every graph as the loaded banks resolve it now: a patch's version over
	// its base's, base graphs that play patched clips rebound.
	Dictionary graphs;
	for (const String &n : names) {
		Ref<WaveGraph> g = find_bank_graph(n);
		if (g.is_valid()) {
			graphs[n] = g;
		}
	}
	result["banks"] = loaded;
	result["graphs"] = graphs;
	return result;
}
