// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — Live Link TCP endpoint for debug game builds.

#include "live_server.h"

#include "live_flag.h"
#include "live_link.h"
#include "live_pairing.h"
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
#include <random>
#include <string>
#include <vector>

#if defined(_WIN32)
extern "C" __declspec(dllimport) int __stdcall AllowSetForegroundWindow(unsigned long p_process);
#if defined(_MSC_VER)
#pragma comment(lib, "user32.lib")
#endif
#endif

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
constexpr size_t SEND_PER_FRAME = 1u << 20; // a flag of several MB goes over a few frames
constexpr int VOICE_LIST_MAX = 256;
constexpr int MAX_UNPAIRED = 3; // of the clients; the rest stay free for paired and local ones
constexpr size_t MAX_LINE_UNPAIRED = 4096;
constexpr double PAIRING_SECONDS = 10.0; // to send the code
constexpr int MAX_WRONG_CODES = 10; // per minute

struct Client {
	Ref<StreamPeerTCP> peer;
	std::string in;
	std::string out;
	size_t out_pos = 0;
	// Per graph: the newest finished voice id already reported, so stats only
	// carry voices that ended since the last poll (plus the playing ones).
	std::map<String, int64_t> ended_sent;
	bool wants_flags = false; // it sent flag_watch
	uint32_t pid = 0; // its process, when it said so
	bool paired = true; // false: another machine that hasn't shown it knows the code
	std::string nonce; // for its proof, this connection's own
	bool spoke = false; // its first line was a request
	bool closing = false; // refused: goes once its answer is out
	double since = 0.0;
};

Ref<TCPServer> g_server;
std::vector<std::unique_ptr<Client>> g_clients;
int32_t g_port = 0;
std::string g_fixed_code; // not a String: Godot's types can't be made before it loads the library
std::string g_code; // "" when nobody needs one
std::string g_salt, g_code_key; // of the code, for its proofs
bool g_pair_local = false;
int g_wrong_codes = 0; // since g_wrong_since: a burst closes the door for a minute
double g_wrong_since = 0.0;

// Live Link exists for debug games only: never the editor, never a release export.
bool allowed() {
#ifdef DEBUG_ENABLED
	Engine *engine = Engine::get_singleton();
	return engine && !engine->is_editor_hint();
#else
	return false;
#endif
}

double now() {
	return double(Time::get_singleton()->get_ticks_usec()) * 1e-6;
}

// Eight letters and digits without the ones people mix up (40 bits).
std::string new_code() {
	static const char letters[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
	std::random_device random;
	std::string c;
	for (int i = 0; i < 8; i++) {
		c.push_back(letters[random() % 32u]);
	}
	return c;
}

// As typed: case, spaces and dashes don't matter.
std::string plain_code(const String &p_code) {
	const CharString u = p_code.to_upper().utf8();
	std::string c;
	for (const char *p = u.get_data(); *p; p++) {
		if (*p != ' ' && *p != '-' && *p != '\t') {
			c.push_back(*p);
		}
	}
	return c;
}

// "127.0.0.1", "::1" and "::ffff:127.0.0.1" however they're written.
bool on_this_machine(const String &p_address) {
	const String a = p_address.to_lower();
	return a.begins_with("127.") || a.begins_with("::ffff:127.") || a == String("::1") || a == String("0:0:0:0:0:0:0:1") || a.begins_with("0:0:0:0:0:ffff:7f") || a.begins_with("::ffff:7f") || a.begins_with("0:0:0:0:0:ffff:127.");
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
	p_client.out += message_line(p_message);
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
	} else if (op == String("flag_watch")) {
		// Flagged moments: from now on this client gets {"type": "flag", "flag": {...}}
		// when the player flags one. The ones that waited for it follow this
		// answer the same way; a call from the game itself has them in it.
		r.merge(live_flag::watch(p_client == nullptr), true);
		if (p_client) {
			p_client->wants_flags = true;
			p_client->pid = uint32_t(int64_t(p_request.get("pid", 0)));
		}
	} else if (op == String("flag_moment")) {
		const int64_t id = live_flag::flag(p_request.get("note", ""), "studio");
		r["flag_id"] = id;
		r["ok"] = id > 0;
		if (id <= 0) {
			r["error"] = "the game doesn't keep the last seconds (wavegraph/live_link/flag_moments is off in its project settings)";
		}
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

// The first request of a client on another machine: hello with proof that it
// knows the code. The answer has ours, so it knows the game does too.
bool pair(Client &p_client, const Dictionary &p_request, Dictionary &r_reply) {
	const double t = now();
	if (t - g_wrong_since > 60.0) {
		g_wrong_codes = 0;
		g_wrong_since = t;
	}
	const std::string theirs = String(p_request.get("nonce", "")).utf8().get_data(), proof = String(p_request.get("proof", "")).utf8().get_data();
	if (String(p_request.get("op", "")) == String("hello") && g_wrong_codes < MAX_WRONG_CODES && !g_code_key.empty() && wgpair::is_random_text(theirs) && wgpair::same(wgpair::proof(g_code_key, false, p_client.nonce, theirs), proof)) {
		p_client.paired = true;
		r_reply["proof"] = String(wgpair::proof(g_code_key, true, p_client.nonce, theirs).c_str());
		return true;
	}
	if (!proof.empty() && ++g_wrong_codes == MAX_WRONG_CODES) {
		UtilityFunctions::print("WaveGraph Live Link: too many wrong pairing codes; pairing is off for a minute");
	}
	r_reply["ok"] = false;
	r_reply["pairing"] = true;
	r_reply["error"] = g_wrong_codes >= MAX_WRONG_CODES ? "too many wrong pairing codes: try again in a minute" : "this game needs its pairing code (it's in the game's output)";
	return false;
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
		if (!p_client.paired || !p_client.spoke) {
			// Not a Live Link client: a port scanner, or a browser, whose next
			// lines would be a web page's requests.
			p_client.closing = true;
			return;
		}
		reply["ok"] = false;
		reply["error"] = String("not a JSON object: ") + json->get_error_message();
		send(p_client, reply);
		return;
	}
	const Dictionary request = json->get_data();
	p_client.spoke = true;
	if (request.has("id")) {
		// Godot's JSON reads every number as a float; echo whole numbers as integers.
		const Variant id = request["id"];
		const bool whole = id.get_type() == Variant::FLOAT && std::floor(double(id)) == double(id) && std::fabs(double(id)) < 9.0e15;
		reply["id"] = whole ? Variant(int64_t(double(id))) : id;
	}
	reply["op"] = request.get("op", "");
	if (p_client.paired || pair(p_client, request, reply)) {
		reply.merge(dispatch(&p_client, request), true);
	} else {
		p_client.closing = true;
	}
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
	while (available > 0 && !p_client.closing) {
		if (!p_client.paired && p_client.in.size() > MAX_LINE_UNPAIRED) {
			return false;
		}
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
	while (handled < MAX_REQUESTS_PER_FRAME && !p_client.closing) {
		const size_t nl = p_client.in.find('\n', start);
		if (nl == std::string::npos) {
			break;
		}
		handle_line(p_client, p_client.in.substr(start, nl - start));
		start = nl + 1;
		handled++;
	}
	p_client.in.erase(0, start);
	if (p_client.in.size() > (p_client.paired ? MAX_LINE : MAX_LINE_UNPAIRED)) {
		return false;
	}
	// Send what fits; the rest waits for the next frame (never block the game).
	size_t budget = SEND_PER_FRAME;
	while (p_client.out_pos < p_client.out.size() && budget > 0) {
		const size_t n = std::min(std::min(p_client.out.size() - p_client.out_pos, size_t(1) << 18), budget);
		PackedByteArray chunk;
		chunk.resize(int64_t(n));
		memcpy(chunk.ptrw(), p_client.out.data() + p_client.out_pos, n);
		const Array put = p_client.peer->put_partial_data(chunk);
		if (put.size() < 2 || int32_t(put[0]) != OK) {
			return false;
		}
		const int64_t sent = put[1];
		p_client.out_pos += size_t(sent);
		budget -= std::min(budget, size_t(sent));
		if (size_t(sent) < n) {
			break;
		}
	}
	if (p_client.out_pos >= p_client.out.size()) {
		p_client.out.clear();
		p_client.out_pos = 0;
	} else if (p_client.out_pos > (8u << 20)) { // seldom: it moves all that waits
		p_client.out.erase(0, p_client.out_pos);
		p_client.out_pos = 0;
	}
	if (p_client.closing && p_client.out.empty()) {
		return false;
	}
	if ((!p_client.paired || p_client.closing) && now() - p_client.since > PAIRING_SECONDS) {
		return false;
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
	live_flag::register_settings();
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
	// Clients on this machine need the code too (tests, a machine people share).
	g_pair_local = OS::get_singleton()->get_environment("WAVEGRAPH_LIVE_PAIR_LOCAL") == String("1");
	if (p_lan || g_pair_local) {
		g_code = g_fixed_code.empty() ? plain_code(OS::get_singleton()->get_environment("WAVEGRAPH_LIVE_CODE")) : g_fixed_code;
		if (g_code.size() < 6) { // empty, or short enough to guess
			g_code = new_code();
		}
		g_salt = wgpair::random_text();
		g_code_key = wgpair::key_of(g_code, g_salt);
	}
	// Several games on one machine: the next free port of a small range.
	for (int32_t k = 0; k < PORT_TRIES && p_port + k <= 65535; k++) {
		if (server->listen(uint16_t(p_port + k), bind) == OK) {
			g_server = server;
			g_port = p_port + k;
			UtilityFunctions::print(String("WaveGraph Live Link: listening on ") + bind + String(":") + String::num_int64(g_port) + (g_code.empty() ? String() : String(g_pair_local ? ". Pairing code for Studio: " : ". Pairing code for Studio on another machine: ") + String::utf8(g_code.c_str())));
			live_flag::start();
			return true;
		}
	}
	UtilityFunctions::print(String("WaveGraph Live Link: ports ") + String::num_int64(p_port) + String("-") + String::num_int64(p_port + PORT_TRIES - 1) + String(" are busy; Live Link is off"));
	g_code.clear();
	g_code_key.clear();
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
		const bool paired = g_code.empty() || (!g_pair_local && on_this_machine(peer->get_connected_host()));
		int unpaired = 0;
		for (const auto &c : g_clients) {
			unpaired += c->paired ? 0 : 1;
		}
		if (int(g_clients.size()) >= MAX_CLIENTS || (!paired && unpaired >= MAX_UNPAIRED)) {
			peer->disconnect_from_host();
			continue;
		}
		peer->set_no_delay(true);
		auto client = std::make_unique<Client>();
		client->peer = peer;
		client->paired = paired;
		client->since = now();
		// The game speaks first: the client checks the protocol before asking
		// anything. Another machine hears who it is only once paired.
		Dictionary hello;
		if (paired) {
			hello = hello_info();
		} else {
			hello["protocol"] = PROTOCOL_VERSION;
			hello["product"] = "WaveGraph";
			hello["engine"] = "Godot";
			hello["pairing"] = true;
			client->nonce = wgpair::random_text();
			hello["salt"] = String(g_salt.c_str());
			hello["nonce"] = String(client->nonce.c_str());
		}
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
	live_flag::frame();
}

std::string message_line(const Dictionary &p_message) {
	const CharString utf8 = JSON::stringify(json_safe(p_message), String(), false).utf8();
	std::string line(utf8.get_data(), size_t(utf8.length()));
	line.push_back('\n');
	return line;
}

bool send_flag(const std::string &p_line) {
	bool sent = false;
	for (auto &c : g_clients) {
		if (c->wants_flags && c->peer->get_status() == StreamPeerSocket::STATUS_CONNECTED) {
#if defined(_WIN32)
			// Windows lets another program come forward only when the one with
			// the keyboard (this game) allows it.
			if (c->pid) {
				AllowSetForegroundWindow(c->pid);
			}
#endif
			c->out += p_line;
			sent = true;
		}
	}
	return sent;
}

void shutdown() {
	live_flag::stop();
	for (auto &c : g_clients) {
		c->peer->disconnect_from_host();
	}
	g_clients.clear();
	if (g_server.is_valid()) {
		g_server->stop();
		g_server.unref();
	}
	g_port = 0;
	g_code.clear();
	g_code_key.clear();
	g_wrong_codes = 0;
}

void set_pairing_code(const String &p_code) {
	g_fixed_code = plain_code(p_code);
}

String pairing_code() {
	return String::utf8(g_code.c_str());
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
	d["flags"] = live_flag::rolling() ? live_flag::FLAG_VERSION : 0; // flagged moments (flag_watch)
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

void WaveGraph::set_live_link_pairing_code(const String &p_code) {
	live_server::set_pairing_code(p_code);
}

String WaveGraph::get_live_link_pairing_code() {
	return live_server::pairing_code();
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
