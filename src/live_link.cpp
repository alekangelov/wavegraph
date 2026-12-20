// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — live link between the editor and a game run from it.

#include "live_link.h"

#include "wave_graph.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/engine_debugger.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <map>
#include <mutex>
#include <set>
#include <vector>

using namespace godot;

namespace godot {
namespace live_link {

std::atomic<bool> g_recording{ false };

namespace {

struct Event {
	uint64_t usec = 0;
	String graph;
	const char *kind = "";
	String input;
	Variant value;
};

std::mutex g_mutex;
std::vector<Event> g_events; // ring buffer, sized at start
size_t g_head = 0; // next write
size_t g_count = 0;
uint64_t g_start_usec = 0;
double g_start_unix = 0.0;
std::map<String, Variant> g_last_value; // graph + input -> last recorded value (polyphony writes each voice)
uint64_t g_dropped = 0; // events overwritten when the ring wrapped
bool g_registered = false;

// Live Link patches and loaded paths. The loader may run on a worker thread.
struct Patch {
	String text;
	bool applied = false; // a loaded graph took it (else it waits for a load)
};
std::mutex g_patch_mutex;
std::map<String, Patch> g_patches;
std::atomic<bool> g_has_patches{ false };
std::set<String> g_loaded;

// Live editing and recording exist for debug games and the editor only: an
// exported release game ignores them (nothing can rewrite its graphs).
bool allowed() {
#ifdef DEBUG_ENABLED
	return true;
#else
	Engine *engine = Engine::get_singleton();
	return engine && engine->is_editor_hint();
#endif
}

[[maybe_unused]] bool capture(const String &p_message, const Array &p_data) {
	return handle_message(p_message, p_data);
}

} // namespace

void ensure_registered() {
#ifdef DEBUG_ENABLED
	if (g_registered) {
		return;
	}
	Engine *engine = Engine::get_singleton();
	if (!engine || engine->is_editor_hint()) {
		return;
	}
	OS *os = OS::get_singleton();
	if (!os || os->get_thread_caller_id() != os->get_main_thread_id()) {
		return; // a threaded load; the next main-thread call registers
	}
	EngineDebugger *dbg = EngineDebugger::get_singleton();
	if (!dbg || !dbg->is_active()) {
		return;
	}
	g_registered = true;
	if (!dbg->has_capture("wavegraph")) {
		dbg->register_message_capture("wavegraph", callable_mp_static(&capture));
	}
#endif
}

void shutdown() {
	if (g_registered) {
		EngineDebugger *dbg = EngineDebugger::get_singleton();
		if (dbg && dbg->has_capture("wavegraph")) {
			dbg->unregister_message_capture("wavegraph");
		}
		g_registered = false;
	}
	g_recording.store(false);
	{
		std::lock_guard<std::mutex> lock(g_patch_mutex);
		g_patches.clear();
		g_loaded.clear();
		g_has_patches.store(false);
	}
	std::lock_guard<std::mutex> lock(g_mutex);
	g_events.clear();
	g_events.shrink_to_fit();
	g_last_value.clear();
}

bool start(int32_t p_max_events) {
	if (!allowed()) {
		return false;
	}
	std::lock_guard<std::mutex> lock(g_mutex);
	g_events.assign(size_t(std::max(16, std::min(p_max_events, 1 << 20))), Event());
	g_head = 0;
	g_count = 0;
	g_dropped = 0;
	g_last_value.clear();
	g_start_usec = Time::get_singleton()->get_ticks_usec();
	g_start_unix = Time::get_singleton()->get_unix_time_from_system();
	g_recording.store(true);
	return true;
}

void record(const String &p_graph, const char *p_kind, const String &p_input, const Variant &p_value) {
	if (!recording() || p_graph.is_empty()) {
		return;
	}
	const uint64_t now = Time::get_singleton()->get_ticks_usec();
	std::lock_guard<std::mutex> lock(g_mutex);
	if (g_events.empty()) {
		return;
	}
	const String key = p_graph + String("\n") + p_input;
	const bool is_set = String(p_kind) == String("set");
	if (is_set) {
		auto it = g_last_value.find(key);
		if (it != g_last_value.end() && it->second == p_value) {
			return; // the same write reaching every voice of a player
		}
		g_last_value[key] = p_value;
	} else if (g_count > 0) {
		const Event &last = g_events[(g_head + g_events.size() - 1) % g_events.size()];
		if (last.kind == p_kind && last.graph == p_graph && last.input == p_input && now - last.usec < 1000) {
			return;
		}
	}
	if (g_count == g_events.size()) {
		g_dropped++; // the oldest event is overwritten
	}
	Event &e = g_events[g_head];
	e.usec = now;
	e.graph = p_graph;
	e.kind = p_kind;
	e.input = p_input;
	e.value = p_value;
	g_head = (g_head + 1) % g_events.size();
	g_count = std::min(g_count + 1, g_events.size());
}

Dictionary stop() {
	g_recording.store(false);
	std::lock_guard<std::mutex> lock(g_mutex);
	Dictionary d;
	d["version"] = 1;
	d["started_unix"] = g_start_unix;
	const uint64_t now = Time::get_singleton()->get_ticks_usec();
	d["duration"] = double(now - g_start_usec) * 1e-6;
	Array events;
	const size_t n = g_events.size();
	for (size_t k = 0; k < g_count; k++) {
		const Event &e = g_events[(g_head + n - g_count + k) % n];
		Dictionary ev;
		ev["t"] = double(e.usec - g_start_usec) * 1e-6;
		ev["graph"] = e.graph;
		ev["kind"] = e.kind;
		ev["input"] = e.input;
		ev["value"] = e.value;
		events.push_back(ev);
	}
	d["events"] = events;
	d["dropped"] = int64_t(g_dropped);
	g_events.clear();
	g_events.shrink_to_fit();
	g_count = 0;
	g_head = 0;
	g_dropped = 0;
	return d;
}

int32_t apply_update(const String &p_path, const String &p_text) {
	if (!allowed()) {
		return 0;
	}
	ResourceLoader *loader = ResourceLoader::get_singleton();
	if (!loader || p_path.is_empty() || !loader->has_cached(p_path)) {
		return 0;
	}
	Ref<WaveGraph> g = loader->get_cached_ref(p_path);
	if (g.is_null()) {
		return 0;
	}
	if (g->from_text(p_text) != OK) {
		return 0;
	}
	g->compile(); // new voices use the new program; playing ones keep theirs
	return 1;
}

namespace {

String first_error(const Array &p_diagnostics) {
	for (int64_t i = 0; i < p_diagnostics.size(); i++) {
		const Dictionary d = p_diagnostics[i];
		if (String(d.get("severity", "")) == String("error")) {
			return d.get("message", "");
		}
	}
	return p_diagnostics.is_empty() ? String("it can't play") : String(Dictionary(p_diagnostics[0]).get("message", ""));
}

Ref<WaveGraph> cached_graph(const String &p_path) {
	ResourceLoader *loader = ResourceLoader::get_singleton();
	if (!loader || p_path.is_empty() || !loader->has_cached(p_path)) {
		return Ref<WaveGraph>();
	}
	return loader->get_cached_ref(p_path);
}

} // namespace

Dictionary update(const String &p_path, const String &p_text) {
	Dictionary r;
	r["path"] = p_path;
	if (!allowed()) {
		r["state"] = "refused";
		r["error"] = "live editing is off in release builds";
		return r;
	}
	if (p_path.is_empty()) {
		r["state"] = "refused";
		r["error"] = "no path";
		return r;
	}
	// Parse first: a text that doesn't parse never reaches a loaded graph.
	// (JSON first, quietly: a typo from a client is no error in the game's log.)
	Ref<JSON> json;
	json.instantiate();
	if (json->parse(p_text) != OK) {
		r["state"] = "refused";
		r["error"] = String("the document doesn't parse (line ") + String::num_int64(json->get_error_line()) + String("): ") + json->get_error_message();
		return r;
	}
	Ref<WaveGraph> probe;
	probe.instantiate();
	if (probe->from_text(p_text) != OK) {
		r["state"] = "refused";
		r["error"] = "the document doesn't parse";
		return r;
	}
	Ref<WaveGraph> g = cached_graph(p_path);
	if (g.is_valid()) {
		const String old = g->to_text();
		g->from_text(p_text);
		if (!g->compile()) {
			const String why = first_error(g->get_diagnostics());
			g->from_text(old); // the game keeps playing the previous document
			g->compile();
			r["state"] = "refused";
			r["error"] = String("doesn't compile: ") + why;
			return r;
		}
		r["state"] = "patched";
	} else {
		r["state"] = "pending";
	}
	std::lock_guard<std::mutex> lock(g_patch_mutex);
	Patch &p = g_patches[p_path];
	p.text = p_text;
	p.applied = g.is_valid();
	g_has_patches.store(true);
	return r;
}

Array revert(const String &p_path) {
	std::vector<String> paths;
	{
		std::lock_guard<std::mutex> lock(g_patch_mutex);
		if (p_path.is_empty()) {
			for (const auto &kv : g_patches) {
				paths.push_back(kv.first);
			}
			g_patches.clear();
		} else if (g_patches.erase(p_path) > 0) {
			paths.push_back(p_path);
		}
		g_has_patches.store(!g_patches.empty());
	}
	Array out;
	for (const String &path : paths) {
		Ref<WaveGraph> g = cached_graph(path);
		if (g.is_valid() && FileAccess::file_exists(path)) {
			if (g->from_text(FileAccess::get_file_as_string(path)) == OK) {
				g->compile();
			}
		}
		out.push_back(path);
	}
	return out;
}

bool patched_text(const String &p_path, String &r_text) {
	if (!g_has_patches.load(std::memory_order_relaxed)) {
		return false;
	}
	std::lock_guard<std::mutex> lock(g_patch_mutex);
	auto it = g_patches.find(p_path);
	if (it == g_patches.end()) {
		return false;
	}
	it->second.applied = true;
	r_text = it->second.text;
	return true;
}

void note_loaded(const String &p_path) {
	if (!allowed() || p_path.is_empty()) {
		return;
	}
	std::lock_guard<std::mutex> lock(g_patch_mutex);
	if (g_loaded.size() < 4096) {
		g_loaded.insert(p_path);
	}
}

Array loaded_paths() {
	std::vector<String> paths;
	{
		std::lock_guard<std::mutex> lock(g_patch_mutex);
		paths.assign(g_loaded.begin(), g_loaded.end());
	}
	ResourceLoader *loader = ResourceLoader::get_singleton();
	Array out;
	for (const String &path : paths) {
		if (loader && loader->has_cached(path)) {
			out.push_back(path);
		}
	}
	return out;
}

Dictionary patch_states() {
	std::lock_guard<std::mutex> lock(g_patch_mutex);
	Dictionary d;
	for (const auto &kv : g_patches) {
		d[kv.first] = kv.second.applied ? "patched" : "pending";
	}
	return d;
}

bool handle_message(const String &p_message, const Array &p_data) {
	if (!allowed()) {
		return false;
	}
	String m = p_message;
	if (m.begins_with("wavegraph:")) {
		m = m.substr(10);
	}
	if (m == "update") {
		if (p_data.size() >= 2) {
			apply_update(p_data[0], p_data[1]);
		}
		return true;
	}
	if (m == "record_start") {
		start(p_data.size() > 0 ? int32_t(p_data[0]) : 8192);
		return true;
	}
	if (m == "record_stop") {
		const Dictionary d = stop();
		EngineDebugger *dbg = EngineDebugger::get_singleton();
		if (dbg && dbg->is_active()) {
			Array payload;
			payload.push_back(d);
			dbg->send_message("wavegraph:recording", payload);
		}
		return true;
	}
	return false;
}

} // namespace live_link
} // namespace godot

// ---------------------------------------------------------------------------
// WaveGraph's static entry points (also used by tests)

int32_t WaveGraph::apply_live_update(const String &p_path, const String &p_text) {
	return live_link::apply_update(p_path, p_text);
}

bool WaveGraph::live_message(const String &p_message, const Array &p_data) {
	return live_link::handle_message(p_message, p_data);
}

Error WaveGraph::live_record_start(int32_t p_max_events) {
	return live_link::start(p_max_events) ? OK : ERR_UNAVAILABLE;
}

Dictionary WaveGraph::live_record_stop() {
	return live_link::stop();
}

bool WaveGraph::live_is_recording() {
	return live_link::recording();
}
