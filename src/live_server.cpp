// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — Live Link TCP endpoint for debug game builds.

#include "live_server.h"

#include "live_link.h"
#include "runtime_api.h"
#include "wave_graph.h"
#include "wave_graph_server.h"
#include "wave_graph_spatial.h"
#include "wave_graph_states.h"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/performance.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/stream_peer_tcp.hpp>
#include <godot_cpp/classes/tcp_server.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace godot;

namespace godot {
namespace live_server {

namespace {

const char *SETTING_PORT = "wavegraph/live_link/port";
const char *SETTING_LAN = "wavegraph/live_link/lan";

constexpr int MAX_CLIENTS = 8;
constexpr size_t MAX_LINE = 32u << 20; // a request line (a document text) may be large, not unbounded
constexpr size_t MAX_PENDING_OUT = 64u << 20; // a client that never reads is dropped
constexpr int MAX_REQUESTS_PER_FRAME = 64; // keeps a burst from stalling one frame
constexpr int READ_CHUNK = 1 << 16;
constexpr int VOICE_LIST_MAX = 256;

struct Client {
	Ref<StreamPeerTCP> peer;
	std::string in;
	std::string out;
	size_t out_pos = 0;
	// Per graph: the newest finished voice id already reported, so stats only
	// carry voices that ended since the last poll (plus the playing ones).
	std::map<String, int64_t> ended_sent;
};

Ref<TCPServer> g_server;
std::vector<std::unique_ptr<Client>> g_clients;
int32_t g_port = 0;

// Live Link exists for debug games only: never the editor, never a release export.
bool allowed() {
#ifdef DEBUG_ENABLED
	Engine *engine = Engine::get_singleton();
	return engine && !engine->is_editor_hint();
#else
	return false;
#endif
}

// JSON has no inf or NaN: they become null (a silent meter is -inf dB).
Variant json_safe(const Variant &p_value) {
	switch (p_value.get_type()) {
		case Variant::FLOAT: {
			const double v = p_value;
			return std::isfinite(v) ? p_value : Variant();
		}
		case Variant::DICTIONARY: {
			const Dictionary in = p_value;
			Dictionary out;
			const Array keys = in.keys();
			for (int64_t i = 0; i < keys.size(); i++) {
				out[String(keys[i])] = json_safe(in[keys[i]]);
			}
			return out;
		}
		case Variant::ARRAY: {
			const Array in = p_value;
			Array out;
			for (int64_t i = 0; i < in.size(); i++) {
				out.push_back(json_safe(in[i]));
			}
			return out;
		}
		default:
			return p_value;
	}
}

void send(Client &p_client, const Dictionary &p_message) {
	const CharString utf8 = JSON::stringify(json_safe(p_message), String(), false).utf8();
	p_client.out.append(utf8.get_data(), size_t(utf8.length()));
	p_client.out.push_back('\n');
}

double db(float p_linear) {
	return p_linear > 0.0f ? 20.0 * std::log10(double(p_linear)) : -INFINITY;
}

Ref<WaveGraph> cached_graph(const String &p_path) {
	ResourceLoader *loader = ResourceLoader::get_singleton();
	if (!loader || p_path.is_empty() || !loader->has_cached(p_path)) {
		return Ref<WaveGraph>();
	}
	return loader->get_cached_ref(p_path);
}

Dictionary stats(Client *p_client, const Dictionary &p_request) {
	Dictionary d;
	d["time"] = double(Time::get_singleton()->get_ticks_usec()) * 1e-6;
	d["mix"] = WaveGraph::get_mix_stats();
	if (AudioServer *as = AudioServer::get_singleton()) {
		d["mix_rate"] = as->get_mix_rate();
		d["output_latency"] = as->get_output_latency();
		Array peak;
		peak.push_back(as->get_bus_peak_volume_left_db(0, 0));
		peak.push_back(as->get_bus_peak_volume_right_db(0, 0));
		d["master_peak_db"] = peak;
	}
	if (Performance *perf = Performance::get_singleton()) {
		d["fps"] = perf->get_monitor(Performance::TIME_FPS);
		d["memory_static"] = perf->get_monitor(Performance::MEMORY_STATIC);
		d["memory_static_max"] = perf->get_monitor(Performance::MEMORY_STATIC_MAX);
	}
	d["recording"] = live_link::recording();
	// Clip storage, streams and banks: bytes and budgets per category, stream
	// counters (starvations, refusals).
	d["memory"] = wgb::runtime_call("memory_stats");

	// Voice registry: counts, categories and the live voices (from the runtime).
	const Dictionary registry = wgb::runtime_call("registry_snapshot", wgb::args(VOICE_LIST_MAX));
	d.merge(registry, true);

	// Loaded graphs: their patch state, recent voices (with how each ended)
	// and, when inspection is on, per-node CPU costs.
	const bool want_voices = bool(p_request.get("graph_voices", true));
	const Dictionary patches = live_link::patch_states();
	const Array paths = live_link::loaded_paths();
	Dictionary graphs;
	for (int64_t i = 0; i < paths.size(); i++) {
		const String path = paths[i];
		Ref<WaveGraph> g = cached_graph(path);
		if (g.is_null()) {
			continue;
		}
		Dictionary gd;
		gd["patch"] = patches.get(path, "");
		gd["inspect"] = g->get_inspect();
		if (g->get_inspect()) {
			const Dictionary costs = g->get_node_costs();
			Dictionary out;
			const Array keys = costs.keys();
			for (int64_t k = 0; k < keys.size(); k++) {
				out[String::num_int64(int64_t(keys[k]))] = costs[keys[k]];
			}
			gd["node_costs"] = out;
		}
		if (want_voices) {
			const Array trace = g->get_voice_trace();
			int64_t no_client = -1;
			int64_t &sent = p_client ? p_client->ended_sent.emplace(path, -1).first->second : no_client;
			int64_t newest_ended = sent;
			Array voices;
			int32_t playing = 0;
			for (int64_t k = 0; k < trace.size(); k++) {
				const Dictionary r = trace[k];
				const int64_t id = r.get("id", -1);
				const String state = r.get("state", "");
				const bool is_playing = state == String("playing") || state == String("virtual");
				if (is_playing) {
					playing++;
				} else if (id <= sent) {
					continue;
				} else {
					newest_ended = std::max(newest_ended, id);
				}
				Dictionary v;
				v["id"] = id;
				v["state"] = state;
				v["seconds"] = r.get("seconds", 0.0);
				v["peak_db"] = db(float(double(r.get("peak", 0.0))));
				v["clip"] = r.get("clip", "");
				// Voice management: why it was stolen, refused or went virtual.
				v["reason"] = r.get("reason", "");
				v["category"] = r.get("category", "");
				v["priority"] = r.get("priority", 0);
				v["virtual_seconds"] = r.get("virtual_seconds", 0.0);
				v["virtual_entries"] = r.get("virtual_entries", 0);
				v["audibility_db"] = r.get("audibility_db", -200.0);
				v["threshold_db"] = r.get("threshold_db", -200.0);
				// The game object it plays on (WaveGraphServer.post), if any.
				if (WaveGraphServer *server = WaveGraphServer::get_singleton()) {
					const String owner = server->owner_of(path, id);
					if (!owner.is_empty()) {
						v["object"] = owner;
					}
				}
				voices.push_back(v);
			}
			sent = newest_ended;
			gd["playing"] = playing;
			gd["voices"] = voices;
		}
		graphs[path] = gd;
	}
	d["graphs"] = graphs;
	// Global states and parameters (Studio's States view follows them).
	if (WaveGraphStates *states = WaveGraphStates::get_singleton()) {
		d["states"] = states->get_snapshot();
	}
	// Sounds posted on game objects: every object with its sounds (up to
	// emitters_max, 64 by default), and the server's main-thread and mixing cost.
	if (WaveGraphServer *server = WaveGraphServer::get_singleton()) {
		if (bool(p_request.get("emitters", true))) {
			d["emitters"] = server->get_emitters(int32_t(p_request.get("emitters_max", 64)));
		}
		d["server"] = server->get_stats();
	}
	return d;
}

Dictionary dispatch(Client *p_client, const Dictionary &p_request) {
	const String op = p_request.get("op", "");
	Dictionary r;
	r["ok"] = true;
	if (op == String("hello")) {
		r.merge(hello_info(), true);
		const int32_t theirs = p_request.get("protocol", 0);
		r["compatible"] = theirs == PROTOCOL_VERSION;
		if (theirs != PROTOCOL_VERSION) {
			r["ok"] = false;
			r["error"] = String("protocol mismatch: the game speaks ") + String::num_int64(PROTOCOL_VERSION) + String(", the client ") + String::num_int64(theirs);
		}
	} else if (op == String("ping")) {
		r["time"] = double(Time::get_singleton()->get_ticks_usec()) * 1e-6;
	} else if (op == String("update")) {
		const Dictionary u = live_link::update(p_request.get("path", ""), p_request.get("text", ""));
		r.merge(u, true);
		r["ok"] = String(u.get("state", "")) != String("refused");
	} else if (op == String("revert")) {
		r["reverted"] = live_link::revert(p_request.get("path", ""));
	} else if (op == String("graphs")) {
		r["graphs"] = live_link::loaded_paths();
		r["patches"] = live_link::patch_states();
	} else if (op == String("stats")) {
		r["stats"] = stats(p_client, p_request);
	} else if (op == String("inspect")) {
		// Per-node CPU costs need inspection on the game's graph (a little CPU).
		const String path = p_request.get("path", "");
		Ref<WaveGraph> g = cached_graph(path);
		if (g.is_null()) {
			r["ok"] = false;
			r["error"] = String("not loaded in the game: ") + path;
		} else {
			g->set_inspect(bool(p_request.get("enabled", true)));
			r["inspect"] = g->get_inspect();
		}
	} else if (op == String("set_state")) {
		// Global states from Studio: the game hears them like WaveGraph.set_state().
		WaveGraphStates *states = WaveGraphStates::get_singleton();
		const String group = p_request.get("group", "");
		const String state = p_request.get("state", "");
		r["ok"] = states != nullptr && !group.is_empty() && !state.is_empty();
		if (bool(r["ok"])) {
			r["changed"] = states->set_state(group, state);
			r["state"] = states->get_state(group);
			r["ok"] = r["state"] == Variant(state);
		}
		if (!bool(r["ok"])) {
			r["error"] = String("can't set state ") + group + String(" = ") + state;
		}
	} else if (op == String("set_global_parameter")) {
		WaveGraphStates *states = WaveGraphStates::get_singleton();
		const String name = p_request.get("name", "");
		r["ok"] = states != nullptr && !name.is_empty();
		if (bool(r["ok"])) {
			states->set_global_parameter(name, double(p_request.get("value", 0.0)));
			r["value"] = states->get_global_parameter(name);
		} else {
			r["error"] = String("can't set global parameter ") + name;
		}
	} else if (op == String("states")) {
		WaveGraphStates *states = WaveGraphStates::get_singleton();
		r["ok"] = states != nullptr;
		if (states) {
			r["states"] = states->get_snapshot();
			r["definitions"] = states->get_definitions_text();
			r["path"] = states->get_loaded_path();
		}
	} else if (op == String("record_start")) {
		const int32_t max_events = p_request.get("max_events", 8192);
		r["ok"] = live_link::start(max_events);
		if (!bool(r["ok"])) {
			r["error"] = "recording is off in release builds";
		}
	} else if (op == String("record_stop")) {
		r["recording"] = live_link::stop();
	} else if (op == String("spatial")) {
		// Rooms, portals, emitters and their paths (WaveGraphAcoustics); asking
		// turns the snapshot on for a couple of seconds.
		WaveGraphSpatial *sp = WaveGraphSpatial::get_singleton();
		r["spatial"] = sp ? json_safe(sp->take_live_snapshot()) : Variant(Dictionary());
	} else {
		r["ok"] = false;
		r["error"] = String("unknown op: ") + op;
	}
	return r;
}

void handle_line(Client &p_client, const std::string &p_line) {
	Ref<JSON> json;
	json.instantiate();
	const String text = String::utf8(p_line.data(), int64_t(p_line.size()));
	if (text.strip_edges().is_empty()) {
		return;
	}
	Dictionary reply;
	reply["type"] = "reply";
	if (json->parse(text) != OK || json->get_data().get_type() != Variant::DICTIONARY) {
		reply["ok"] = false;
		reply["error"] = String("not a JSON object: ") + json->get_error_message();
		send(p_client, reply);
		return;
	}
	const Dictionary request = json->get_data();
	if (request.has("id")) {
		// Godot's JSON reads every number as a float; echo whole numbers as integers.
		const Variant id = request["id"];
		const bool whole = id.get_type() == Variant::FLOAT && std::floor(double(id)) == double(id) && std::fabs(double(id)) < 9.0e15;
		reply["id"] = whole ? Variant(int64_t(double(id))) : id;
	}
	reply["op"] = request.get("op", "");
	reply.merge(dispatch(&p_client, request), true);
	send(p_client, reply);
}

// Reads what arrived and answers complete lines. False: drop the client.
bool pump(Client &p_client) {
	if (p_client.peer->poll() != OK) {
		return false;
	}
	const StreamPeerSocket::Status status = p_client.peer->get_status();
	if (status == StreamPeerSocket::STATUS_CONNECTING) {
		return true;
	}
	if (status != StreamPeerSocket::STATUS_CONNECTED) {
		return false;
	}
	int32_t available = p_client.peer->get_available_bytes();
	while (available > 0) {
		const Array got = p_client.peer->get_partial_data(std::min(available, READ_CHUNK));
		if (got.size() < 2 || int32_t(got[0]) != OK) {
			return false;
		}
		const PackedByteArray bytes = got[1];
		if (bytes.is_empty()) {
			break;
		}
		p_client.in.append(reinterpret_cast<const char *>(bytes.ptr()), size_t(bytes.size()));
		available -= int32_t(bytes.size());
	}
	int handled = 0;
	size_t start = 0;
	while (handled < MAX_REQUESTS_PER_FRAME) {
		const size_t nl = p_client.in.find('\n', start);
		if (nl == std::string::npos) {
			break;
		}
		handle_line(p_client, p_client.in.substr(start, nl - start));
		start = nl + 1;
		handled++;
	}
	p_client.in.erase(0, start);
	if (p_client.in.size() > MAX_LINE) {
		return false;
	}
	// Send what fits; the rest waits for the next frame (never block the game).
	while (p_client.out_pos < p_client.out.size()) {
		const size_t n = std::min(p_client.out.size() - p_client.out_pos, size_t(1) << 20);
		PackedByteArray chunk;
		chunk.resize(int64_t(n));
		memcpy(chunk.ptrw(), p_client.out.data() + p_client.out_pos, n);
		const Array put = p_client.peer->put_partial_data(chunk);
		if (put.size() < 2 || int32_t(put[0]) != OK) {
			return false;
		}
		const int64_t sent = put[1];
		p_client.out_pos += size_t(sent);
		if (size_t(sent) < n) {
			break;
		}
	}
	if (p_client.out_pos >= p_client.out.size()) {
		p_client.out.clear();
		p_client.out_pos = 0;
	} else if (p_client.out_pos > (1u << 20)) {
		p_client.out.erase(0, p_client.out_pos);
		p_client.out_pos = 0;
	}
	return p_client.out.size() - p_client.out_pos <= MAX_PENDING_OUT;
}

} // namespace

void register_settings() {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}
	auto add = [ps](const char *p_name, const Variant &p_default, Variant::Type p_type, PropertyHint p_hint, const char *p_hint_string) {
		if (!ps->has_setting(p_name)) {
			ps->set_setting(p_name, p_default);
		}
		ps->set_initial_value(p_name, p_default);
		Dictionary info;
		info["name"] = p_name;
		info["type"] = p_type;
		info["hint"] = p_hint;
		info["hint_string"] = p_hint_string;
		ps->add_property_info(info);
	};
	add(SETTING_PORT, DEFAULT_PORT, Variant::INT, PROPERTY_HINT_RANGE, "0,65535");
	add(SETTING_LAN, false, Variant::BOOL, PROPERTY_HINT_NONE, "");
}

void startup() {
	if (!allowed()) {
		return;
	}
	ProjectSettings *ps = ProjectSettings::get_singleton();
	const int32_t p = ps ? int32_t(ps->get_setting(SETTING_PORT, DEFAULT_PORT)) : DEFAULT_PORT;
	const bool lan = ps ? bool(ps->get_setting(SETTING_LAN, false)) : false;
	if (p > 0) {
		listen(p, lan);
	}
}

bool listen(int32_t p_port, bool p_lan) {
	if (!allowed()) {
		return false;
	}
	shutdown();
	if (p_port <= 0) {
		return true;
	}
	Ref<TCPServer> server;
	server.instantiate();
	const String bind = p_lan ? String("*") : String("127.0.0.1");
	// Several games on one machine: the next free port of a small range.
	for (int32_t k = 0; k < PORT_TRIES && p_port + k <= 65535; k++) {
		if (server->listen(uint16_t(p_port + k), bind) == OK) {
			g_server = server;
			g_port = p_port + k;
			UtilityFunctions::print(String("WaveGraph Live Link: listening on ") + bind + String(":") + String::num_int64(g_port));
			return true;
		}
	}
	UtilityFunctions::print(String("WaveGraph Live Link: ports ") + String::num_int64(p_port) + String("-") + String::num_int64(p_port + PORT_TRIES - 1) + String(" are busy; Live Link is off"));
	return false;
}

void frame() {
	if (g_server.is_null()) {
		return;
	}
	while (g_server->is_connection_available()) {
		Ref<StreamPeerTCP> peer = g_server->take_connection();
		if (peer.is_null()) {
			break;
		}
		if (int(g_clients.size()) >= MAX_CLIENTS) {
			peer->disconnect_from_host();
			continue;
		}
		peer->set_no_delay(true);
		auto client = std::make_unique<Client>();
		client->peer = peer;
		// The game speaks first: the client checks the protocol before asking anything.
		Dictionary hello = hello_info();
		hello["type"] = "hello";
		send(*client, hello);
		g_clients.push_back(std::move(client));
	}
	for (size_t i = 0; i < g_clients.size();) {
		if (!pump(*g_clients[i])) {
			g_clients[i]->peer->disconnect_from_host();
			g_clients.erase(g_clients.begin() + int64_t(i));
		} else {
			i++;
		}
	}
}

void shutdown() {
	for (auto &c : g_clients) {
		c->peer->disconnect_from_host();
	}
	g_clients.clear();
	if (g_server.is_valid()) {
		g_server->stop();
		g_server.unref();
	}
	g_port = 0;
}

int32_t port() {
	return g_port;
}

int32_t client_count() {
	return int32_t(g_clients.size());
}

Dictionary hello_info() {
	Dictionary d;
	d["protocol"] = PROTOCOL_VERSION;
	d["product"] = "WaveGraph";
	ProjectSettings *ps = ProjectSettings::get_singleton();
	d["project"] = ps ? String(ps->get_setting("application/config/name", "")) : String();
	d["project_version"] = ps ? String(ps->get_setting("application/config/version", "")) : String();
	const Dictionary v = Engine::get_singleton()->get_version_info();
	d["engine"] = String("Godot ") + String(v.get("string", ""));
	d["pid"] = OS::get_singleton()->get_process_id();
	d["platform"] = OS::get_singleton()->get_name();
	d["host"] = OS::get_singleton()->get_environment("COMPUTERNAME").is_empty() ? OS::get_singleton()->get_environment("HOSTNAME") : OS::get_singleton()->get_environment("COMPUTERNAME");
#ifdef DEBUG_ENABLED
	d["build"] = "debug";
#else
	d["build"] = "release";
#endif
	d["port"] = g_port;
	d["mix_rate"] = AudioServer::get_singleton() ? AudioServer::get_singleton()->get_mix_rate() : 0.0;
	return d;
}

Dictionary handle_request(const Dictionary &p_request) {
	return dispatch(nullptr, p_request);
}

} // namespace live_server
} // namespace godot

// ---------------------------------------------------------------------------
// WaveGraph's static entry points

int32_t WaveGraph::get_live_link_port() {
	return live_server::port();
}

Error WaveGraph::live_link_listen(int32_t p_port, bool p_lan) {
	return live_server::listen(p_port, p_lan) ? OK : ERR_UNAVAILABLE;
}

Dictionary WaveGraph::live_request(const Dictionary &p_request) {
#ifdef DEBUG_ENABLED
	return live_server::handle_request(p_request);
#else
	Dictionary d;
	d["ok"] = false;
	d["error"] = "Live Link is off in release builds";
	return d;
#endif
}
