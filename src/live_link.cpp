// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — live link between the editor and a game run from it.

#include "live_link.h"

#include "runtime_api.h"
#include "wave_graph.h"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/engine_debugger.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

#include <algorithm>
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
	Dictionary fields; // record_event(): voice, object, position, music, ...
};

std::mutex g_mutex;
// Captures (README "Captures"): what was in force when recording started,
// and the last recorded position of each object and of the listener (a
// transform is recorded only when it moved).
// (Godot values live behind a pointer: no Godot type may be built while the
// library loads.)
double g_rate = 48000.0;
struct CaptureStart {
	Dictionary states; // group -> state
	Dictionary globals; // name -> value
	String states_file;
};
CaptureStart *g_capture_start = nullptr;
std::map<uint64_t, Vector3> g_last_position;
Vector3 g_last_listener[4];
bool g_has_listener = false;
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
	g_last_position.clear();
	delete g_capture_start;
	g_capture_start = nullptr;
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
	g_last_position.clear();
	g_has_listener = false;
	delete g_capture_start;
	g_capture_start = new CaptureStart();
	AudioServer *as = AudioServer::get_singleton();
	g_rate = as ? double(as->get_mix_rate()) : 48000.0;
	if (wgb::runtime_loaded()) {
		// The global states in force now: a replay starts from them.
		wgb::Text file, snap;
		wgapi.wg_states_save(wgb::rt(), file.get());
		g_capture_start->states_file = file.string();
		wgapi.wg_states_snapshot(wgb::rt(), snap.get());
		const Variant v = wgb::decode(snap.c_str());
		if (v.get_type() == Variant::DICTIONARY) {
			const Dictionary d = v;
			const Dictionary groups = d.get("groups", Dictionary());
			const Array gk = groups.keys();
			for (int64_t i = 0; i < gk.size(); i++) {
				const String s = Dictionary(groups[gk[i]]).get("state", "");
				if (!s.is_empty()) {
					g_capture_start->states[gk[i]] = s;
				}
			}
			const Dictionary params = d.get("parameters", Dictionary());
			const Array pk = params.keys();
			for (int64_t i = 0; i < pk.size(); i++) {
				g_capture_start->globals[pk[i]] = Dictionary(params[pk[i]]).get("value", 0.0);
			}
		}
	}
	g_start_usec = Time::get_singleton()->get_ticks_usec();
	g_start_unix = Time::get_singleton()->get_unix_time_from_system();
	g_recording.store(true);
	return true;
}

namespace {

// With g_mutex held: the next ring slot (the oldest event when full).
Event &push_event(uint64_t p_now) {
	if (g_count == g_events.size()) {
		g_dropped++; // the oldest event is overwritten
	}
	Event &e = g_events[g_head];
	e = Event();
	e.usec = p_now;
	g_head = (g_head + 1) % g_events.size();
	g_count = std::min(g_count + 1, g_events.size());
	return e;
}

} // namespace

void record_event(const char *p_kind, const Dictionary &p_fields) {
	if (live_flag::rolling()) {
		live_flag::event(p_kind, p_fields);
	}
	if (!recording()) {
		return;
	}
	const uint64_t now = Time::get_singleton()->get_ticks_usec();
	std::lock_guard<std::mutex> lock(g_mutex);
	if (g_events.empty()) {
		return;
	}
	if (String(p_kind) == String("set")) {
		// One write reaching several voices, or the same value again.
		const String key = String(p_fields.get("graph", "")) + String("\n") + String(p_fields.get("voice", "")) + String("\n") + String(p_fields.get("input", ""));
		const Variant value = p_fields.get("value", Variant());
		auto it = g_last_value.find(key);
		if (it != g_last_value.end() && it->second == value) {
			return;
		}
		g_last_value[key] = value;
	}
	Event &e = push_event(now);
	e.kind = p_kind;
	e.graph = p_fields.get("graph", "");
	e.fields = p_fields.duplicate();
}

bool record_moved(uint64_t p_object, const Vector3 &p_position) {
	if (live_flag::rolling()) {
		live_flag::moved(p_object, p_position);
	}
	if (!recording()) {
		return false;
	}
	std::lock_guard<std::mutex> lock(g_mutex);
	auto it = g_last_position.find(p_object);
	if (it != g_last_position.end() && it->second.distance_squared_to(p_position) < 1e-6f) {
		return false;
	}
	g_last_position[p_object] = p_position;
	return true;
}

bool record_listener_moved(const Vector3 &p_position, const Vector3 &p_right, const Vector3 &p_up, const Vector3 &p_back) {
	if (live_flag::rolling()) {
		live_flag::listener_moved(p_position, p_right, p_up, p_back);
	}
	if (!recording()) {
		return false;
	}
	std::lock_guard<std::mutex> lock(g_mutex);
	const Vector3 now[4] = { p_position, p_right, p_up, p_back };
	if (g_has_listener) {
		bool same = true;
		for (int i = 0; i < 4; i++) {
			same = same && g_last_listener[i].distance_squared_to(now[i]) < 1e-6f;
		}
		if (same) {
			return false;
		}
	}
	for (int i = 0; i < 4; i++) {
		g_last_listener[i] = now[i];
	}
	g_has_listener = true;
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
	const String key = p_graph + String("\n\n") + p_input;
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
	Event &e = push_event(now);
	e.graph = p_graph;
	e.kind = p_kind;
	e.input = p_input;
	e.value = p_value;
}

Dictionary stop() {
	g_recording.store(false);
	std::lock_guard<std::mutex> lock(g_mutex);
	Dictionary d;
	d["format"] = "wavegraph_capture";
	d["version"] = 2;
	d["started_unix"] = g_start_unix;
	d["rate"] = g_rate;
	const uint64_t now = Time::get_singleton()->get_ticks_usec();
	d["duration"] = double(now - g_start_usec) * 1e-6;
	Array events;
	std::set<String> graphs, musics;
	const size_t n = g_events.size();
	for (size_t k = 0; k < g_count; k++) {
		const Event &e = g_events[(g_head + n - g_count + k) % n];
		Dictionary ev = e.fields.is_empty() ? Dictionary() : e.fields.duplicate();
		const double t = double(e.usec - g_start_usec) * 1e-6;
		ev["t"] = t;
		ev["frame"] = int64_t(Math::round(t * g_rate));
		ev["kind"] = e.kind;
		if (e.fields.is_empty()) {
			ev["graph"] = e.graph;
			ev["input"] = e.input;
			ev["value"] = e.value;
		}
		const String graph = ev.get("graph", "");
		if (!graph.is_empty()) {
			graphs.insert(graph);
		}
		const String music = ev.get("music", "");
		if (!music.is_empty()) {
			musics.insert(music);
		}
		events.push_back(ev);
	}
	d["events"] = events;
	d["dropped"] = int64_t(g_dropped);
	if (g_capture_start) {
		d["states"] = g_capture_start->states;
		d["globals"] = g_capture_start->globals;
		if (!g_capture_start->states_file.is_empty()) {
			d["states_file"] = g_capture_start->states_file;
		}
		delete g_capture_start;
		g_capture_start = nullptr;
	}
	// The documents as the game had them (a Live Link patch wins over the file).
	Dictionary graph_texts, music_texts;
	for (const String &p : graphs) {
		String text;
		if (!patched_text(p, text)) {
			text = FileAccess::get_file_as_string(p);
		}
		if (!text.is_empty()) {
			graph_texts[p] = text;
		}
	}
	for (const String &p : musics) {
		const String text = FileAccess::get_file_as_string(p);
		if (!text.is_empty()) {
			music_texts[p] = text;
		}
	}
	d["graphs"] = graph_texts;
	d["musics"] = music_texts;
	g_last_position.clear();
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

Dictionary WaveGraph::render_capture(const Dictionary &p_capture, const Dictionary &p_options) {
	Dictionary r;
	ERR_FAIL_COND_V_MSG(!wgb::runtime_loaded(), r, "WaveGraph.render_capture: the runtime isn't loaded.");
	// The render's length: the last event (or the duration) plus the tail.
	const double rate = double(p_options.get("rate", p_capture.get("rate", 48000.0)));
	const double capture_rate = double(p_capture.get("rate", rate));
	double last = double(p_capture.get("duration", 0.0));
	const Array events = p_capture.get("events", Array());
	for (int64_t i = 0; i < events.size(); i++) {
		const Dictionary e = events[i];
		last = std::max(last, e.has("frame") ? double(e["frame"]) / capture_rate : double(e.get("t", 0.0)));
	}
	int64_t frames = int64_t(Math::ceil((last + double(p_options.get("tail", 2.0))) * rate)) + 1;
	if (p_options.has("max_frames")) {
		frames = int64_t(p_options["max_frames"]);
	}
	ERR_FAIL_COND_V_MSG(frames <= 0 || frames > int64_t(rate * 3600.0), r, "WaveGraph.render_capture: the capture is empty or longer than an hour.");
	std::vector<float> out(size_t(frames) * 2);
	const CharString capture = JSON::stringify(p_capture, "", true, true).utf8();
	const CharString options = JSON::stringify(p_options, "", true, true).utf8();
	wgb::Text info;
	const int64_t got = wgapi.wg_capture_render(wgb::rt(), capture.get_data(), options.get_data(), frames, out.data(), info.get());
	const Variant v = wgb::decode(info.c_str());
	if (v.get_type() == Variant::DICTIONARY) {
		r = v;
	}
	r["ok"] = got >= 0;
	PackedVector2Array samples;
	if (got > 0) {
		samples.resize(got);
		Vector2 *w = samples.ptrw();
		for (int64_t i = 0; i < got; i++) {
			w[i] = Vector2(out[size_t(i) * 2], out[size_t(i) * 2 + 1]);
		}
	}
	r["samples"] = samples;
	return r;
}
