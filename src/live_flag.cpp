// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — flag the moment something sounds wrong (see live_flag.h).

#include "live_flag.h"

#include "live_link.h"
#include "live_server.h"
#include "runtime_api.h"
#include "wave_graph.h"
#include "wave_graph_server.h"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/engine_debugger.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace godot;

namespace godot {
namespace live_flag {

std::atomic<bool> g_rolling{ false };

namespace {

const char *SETTING_ON = "wavegraph/live_link/flag_moments";
const char *SETTING_KEY = "wavegraph/live_link/flag_key";

constexpr uint64_t WINDOW_USEC = 10000000; // what a flag shows and replays
// Kept longer than the window: a sound that began before the window replays
// from its real start when that is still in here.
constexpr uint64_t HISTORY_USEC = 60000000;
constexpr size_t EVENTS = 16384;
constexpr size_t MOVES = 32768;
constexpr size_t LISTENER_MOVES = 4096;
constexpr size_t VOICES_MAX = 2048;
constexpr size_t PENDING_MAX = 8; // flags waiting for Studio
constexpr uint64_t MOVE_EVERY_USEC = 33000; // per object: positions at up to 30 a second

enum class Kind : uint8_t {
	SET,
	FIRE,
	STOP,
	GRAPH_FIRE,
	STATE,
	GLOBAL,
	MUSIC,
};

struct Event {
	uint64_t usec = 0;
	Kind kind = Kind::SET;
	int64_t voice = 0; // a VoiceRec's id
	const char *music_kind = ""; // a literal
	String name; // graph (GRAPH_FIRE), group, global parameter or music path
	String input;
	Variant value;
	double ramp = 0.0; // music_tempo
};

struct Move {
	uint64_t usec = 0;
	uint64_t object = 0;
	float position[3] = {};
};

struct ListenerMove {
	uint64_t usec = 0;
	Vector3 v[4]; // position, right, up, back
};

struct VoiceRec {
	int64_t id = 0;
	int64_t handle = 0; // WaveGraphServer's, 0: a player's voice
	int64_t trace = -1;
	uint64_t object = 0;
	String graph;
	uint64_t start = 0;
	uint64_t ended = 0; // when it was seen ending (0: not yet)
	Dictionary params; // the values it started with
	Dictionary settings; // posts
	Dictionary folded; // values at the ring's tail (writes that left the ring)
	Dictionary last; // values now
};

struct MusicRec {
	bool playing = false;
	uint64_t start = 0;
	uint64_t changed = 0; // the last state change since it started, 0: none
	String initial; // the state it was started in or changed to
	Dictionary params;
	double tempo = 0.0;
	String tempo_mode;
};

// Everything Godot-typed lives behind this pointer: nothing Godot may be
// built while the library loads.
struct Record {
	uint64_t started = 0;
	uint64_t complete_from = 0; // later than started once a full ring dropped events early
	std::vector<Event> events;
	size_t head = 0, count = 0;
	std::vector<Move> moves;
	size_t move_head = 0, move_count = 0;
	std::vector<ListenerMove> listener;
	size_t listener_head = 0, listener_count = 0;

	std::map<int64_t, VoiceRec> voices;
	std::map<int64_t, int64_t> by_handle;
	std::map<std::pair<String, int64_t>, int64_t> by_trace;
	int64_t next_voice = 1;

	// State at the ring's tail.
	std::map<uint64_t, Move> move_base;
	std::map<uint64_t, Move> move_last;
	ListenerMove listener_base;
	ListenerMove listener_last;
	Dictionary states_base; // group -> state
	Dictionary globals_base;
	std::map<String, MusicRec> music_base;
};

std::mutex g_mutex; // game-code threads only; the audio thread never comes here
Record *g_record = nullptr;
std::deque<std::string> *g_pending = nullptr; // messages waiting for Studio
int64_t g_next_flag = 1;
int64_t g_lost_flags = 0; // waited for Studio, then pushed out by newer ones
uint32_t g_key = 0; // Key with its modifier mask
String *g_key_name = nullptr;
bool g_key_down = false;

uint64_t now_usec() {
	return Time::get_singleton()->get_ticks_usec();
}

// --- The ring (g_mutex held) ----------------------------------------------------

void apply_music(std::map<String, MusicRec> &r_music, const Event &p_e) {
	MusicRec &m = r_music[p_e.name];
	const String kind = p_e.music_kind;
	if (kind == String("music_play")) {
		m.playing = true;
		m.start = p_e.usec;
		m.changed = 0;
		m.initial = p_e.value.get_type() == Variant::STRING ? String(p_e.value) : String();
	} else if (kind == String("music_stop")) {
		m.playing = false;
	} else if (kind == String("music_state")) {
		m.initial = p_e.value;
		m.changed = p_e.usec;
	} else if (kind == String("music_param")) {
		m.params[p_e.input] = p_e.value;
	} else if (kind == String("music_tempo")) {
		m.tempo = p_e.value;
	} else if (kind == String("music_tempo_mode")) {
		m.tempo_mode = p_e.value;
	}
}

// The oldest event leaves the ring: what it changed becomes the base state.
void fold(Record &r, const Event &p_e) {
	switch (p_e.kind) {
		case Kind::SET: {
			auto it = r.voices.find(p_e.voice);
			if (it != r.voices.end()) {
				it->second.folded[p_e.input] = p_e.value;
			}
			break;
		}
		case Kind::STATE:
			r.states_base[p_e.name] = p_e.value;
			break;
		case Kind::GLOBAL:
			r.globals_base[p_e.name] = p_e.value;
			break;
		case Kind::MUSIC:
			apply_music(r.music_base, p_e);
			break;
		default:
			break; // a fire or a stop leaves nothing behind
	}
}

void forget_voice(Record &r, std::map<int64_t, VoiceRec>::iterator p_it) {
	const VoiceRec &v = p_it->second;
	if (v.handle) {
		r.by_handle.erase(v.handle);
	}
	auto t = r.by_trace.find({ v.graph, v.trace });
	if (t != r.by_trace.end() && t->second == v.id) {
		r.by_trace.erase(t);
	}
	r.voices.erase(p_it);
}

void trim(Record &r, uint64_t p_now) {
	const uint64_t from = p_now > HISTORY_USEC ? p_now - HISTORY_USEC : 0;
	const size_t n = r.events.size();
	while (r.count > 0) {
		Event &e = r.events[(r.head + n - r.count) % n];
		if (e.usec >= from && r.count < n) {
			break;
		}
		if (e.usec >= from) {
			r.complete_from = std::max(r.complete_from, e.usec + 1);
		}
		fold(r, e);
		e = Event(); // let go of its strings now
		r.count--;
	}
	const size_t mn = r.moves.size();
	while (r.move_count > 0) {
		const Move &m = r.moves[(r.move_head + mn - r.move_count) % mn];
		if (m.usec >= from && r.move_count < mn) {
			break;
		}
		r.move_base[m.object] = m;
		r.move_count--;
	}
	const size_t ln = r.listener.size();
	while (r.listener_count > 0) {
		const ListenerMove &m = r.listener[(r.listener_head + ln - r.listener_count) % ln];
		if (m.usec >= from && r.listener_count < ln) {
			break;
		}
		r.listener_base = m;
		r.listener_count--;
	}
	if (r.voices.size() > VOICES_MAX) {
		// Ended voices that left the window first, then the oldest of all.
		for (auto it = r.voices.begin(); it != r.voices.end() && r.voices.size() > VOICES_MAX * 3 / 4;) {
			auto next = std::next(it);
			if (it->second.ended && it->second.ended < from) {
				forget_voice(r, it);
			}
			it = next;
		}
		while (r.voices.size() > VOICES_MAX) {
			forget_voice(r, r.voices.begin());
		}
	}
	if (r.move_last.size() > VOICES_MAX * 2) {
		for (auto it = r.move_last.begin(); it != r.move_last.end();) {
			if (it->second.usec < from) {
				r.move_base.erase(it->first);
				it = r.move_last.erase(it);
			} else {
				++it;
			}
		}
	}
}

void push(Record &r, Event &&p_e) {
	trim(r, p_e.usec);
	r.events[r.head] = std::move(p_e);
	r.head = (r.head + 1) % r.events.size();
	r.count++;
}

VoiceRec *voice_by_handle(Record &r, int64_t p_handle) {
	auto h = r.by_handle.find(p_handle);
	if (h == r.by_handle.end()) {
		return nullptr;
	}
	auto v = r.voices.find(h->second);
	return v == r.voices.end() ? nullptr : &v->second;
}

VoiceRec &add_voice(Record &r, const String &p_graph, int64_t p_trace, int64_t p_handle) {
	VoiceRec v;
	v.id = r.next_voice++;
	v.graph = p_graph;
	v.trace = p_trace;
	v.handle = p_handle;
	v.start = now_usec();
	if (p_handle) {
		r.by_handle[p_handle] = v.id;
	}
	r.by_trace[{ p_graph, p_trace }] = v.id;
	return r.voices.emplace(v.id, std::move(v)).first->second;
}

// True when the value is new for the voice (one write often repeats).
bool note_value(VoiceRec &r_v, const String &p_input, const Variant &p_value) {
	if (r_v.last.has(p_input) && r_v.last[p_input] == p_value) {
		return false;
	}
	r_v.last[p_input] = p_value;
	return true;
}

// --- Building a flag (the writer thread, from a Shot) ------------------------------

// All a flag needs, copied on the main thread in one go so it is one moment.
// Nothing in it is shared with what the game goes on changing.
struct Shot {
	Record r; // only what can be in the window
	uint64_t now = 0;
	double rate = 48000.0;
	int64_t id = 0;
	double unix_time = 0.0;
	String note, source;
	std::map<String, std::vector<std::string>> traces; // graph -> pieces of get_voice_trace(), as the runtime wrote them
	std::map<int64_t, WaveGraphServer::SoundInfo> sounds; // by handle
	std::map<int64_t, String> owners; // by handle: sounds that ended
	std::map<String, String> patched; // graphs Studio changed while the game runs
	std::string states, states_file;
};

double db(double p_linear) {
	return p_linear > 0.0 ? 20.0 * std::log10(p_linear) : -200.0;
}

Array vec3(const Vector3 &p_v) {
	Array a;
	a.push_back(p_v.x);
	a.push_back(p_v.y);
	a.push_back(p_v.z);
	return a;
}

Array vec3(const float *p_v) {
	Array a;
	a.push_back(p_v[0]);
	a.push_back(p_v[1]);
	a.push_back(p_v[2]);
	return a;
}

struct Alive {
	const VoiceRec *v = nullptr;
	Dictionary trace;
	uint64_t end = 0;
	bool playing = false;
};

struct Builder {
	const Shot &shot;
	const Record &r;
	uint64_t now, from, lead; // the key press, the window's start, the replay's start
	double rate;
	std::vector<Alive> alive;
	std::map<uint64_t, int64_t> objects; // instance id -> a small number
	std::vector<std::pair<double, Dictionary>> events; // by time
	Array notes;
	// Made once: a full ring is thousands of events.
	const String k_t = "t", k_frame = "frame", k_kind = "kind", k_graph = "graph", k_voice = "voice", k_input = "input", k_value = "value", k_object = "object", k_position = "position";
	const String kind_set = "set";

	int64_t object_number(uint64_t p_object) {
		auto it = objects.find(p_object);
		if (it == objects.end()) {
			it = objects.emplace(p_object, int64_t(objects.size()) + 1).first;
		}
		return it->second;
	}

	Dictionary &put(uint64_t p_usec, const String &p_kind) {
		Dictionary e;
		const double t = double(p_usec > lead ? p_usec - lead : 0) * 1e-6;
		e[k_t] = t;
		e[k_frame] = int64_t(Math::round(t * rate));
		e[k_kind] = p_kind;
		events.emplace_back(t, e);
		last = e;
		return last;
	}
	Dictionary last; // put()'s event: a Dictionary is a reference

	double at(uint64_t p_usec) const { // seconds from the window's start; negative before it
		return (double(p_usec) - double(from)) * 1e-6;
	}
};

Dictionary voice_trace(const Shot &p_shot, std::map<String, std::map<int64_t, Dictionary>> &r_cache, const String &p_graph, int64_t p_id) {
	auto it = r_cache.find(p_graph);
	if (it == r_cache.end()) {
		it = r_cache.emplace(p_graph, std::map<int64_t, Dictionary>()).first;
		auto texts = p_shot.traces.find(p_graph);
		for (size_t k = 0; texts != p_shot.traces.end() && k < texts->second.size(); k++) {
			const Variant list = wgb::decode(texts->second[k].c_str());
			if (list.get_type() != Variant::ARRAY) {
				continue;
			}
			const Array trace = list;
			for (int64_t i = 0; i < trace.size(); i++) {
				const Dictionary d = trace[i];
				it->second[int64_t(d.get("id", -1))] = d;
			}
		}
	}
	auto v = it->second.find(p_id);
	return v == it->second.end() ? Dictionary() : v->second;
}

// Which voices sounded in the window, and until when.
void find_alive(Builder &b) {
	std::map<String, std::map<int64_t, Dictionary>> traces;
	for (const auto &kv : b.r.voices) {
		const VoiceRec &v = kv.second;
		if (v.start > b.now || (v.ended && v.ended < b.from)) {
			continue;
		}
		Alive a;
		a.v = &v;
		a.trace = voice_trace(b.shot, traces, v.graph, v.trace);
		if (a.trace.is_empty()) {
			continue; // the graph was unloaded, or 256 newer voices took its record
		}
		const String state = a.trace.get("state", "");
		if (state == String("free")) {
			continue; // made but never played
		}
		a.playing = state == String("playing") || state == String("virtual");
		if (a.playing) {
			a.end = b.now;
		} else {
			a.end = std::min(b.now, v.start + uint64_t(double(a.trace.get("seconds", 0.0)) * 1e6));
			if (v.ended) {
				a.end = std::min(a.end, v.ended);
			}
		}
		if (a.end < b.from) {
			continue;
		}
		b.alive.push_back(a);
	}
}

// Values of a voice at the replay's start: its own start values when it
// began in the ring, else what they had become.
Dictionary values_at_start(const Builder &b, const VoiceRec &p_v) {
	Dictionary values = p_v.params.duplicate();
	if (p_v.start < b.lead) {
		const Array k = p_v.folded.keys();
		for (int64_t i = 0; i < k.size(); i++) {
			values[k[i]] = p_v.folded[k[i]];
		}
		const size_t n = b.r.events.size();
		for (size_t i = 0; i < b.r.count; i++) {
			const Event &e = b.r.events[(b.r.head + n - b.r.count + i) % n];
			if (e.usec >= b.lead) {
				break;
			}
			if (e.kind == Kind::SET && e.voice == p_v.id) {
				values[e.input] = e.value;
			}
		}
	}
	return values;
}

void put_voice_start(Builder &b, const Alive &a) {
	const VoiceRec &v = *a.v;
	Dictionary &e = b.put(v.start, "post");
	e["graph"] = v.graph;
	e["voice"] = v.id;
	if (v.object) {
		e["object"] = b.object_number(v.object);
	}
	const Dictionary params = values_at_start(b, v);
	if (!params.is_empty()) {
		e["params"] = params;
	}
	if (!v.settings.is_empty()) {
		e["settings"] = v.settings;
	}
	if (a.trace.has("random")) {
		e["random"] = a.trace["random"];
	}
	if (v.start < b.lead) {
		e["skip"] = double(b.lead - v.start) * 1e-6;
	}
}

void put_music_start(Builder &b, const String &p_path, const MusicRec &m) {
	if (!m.tempo_mode.is_empty()) {
		Dictionary &e = b.put(b.lead, "music_tempo_mode");
		e["music"] = p_path;
		e["value"] = m.tempo_mode;
	}
	if (m.tempo > 0.0) {
		Dictionary &e = b.put(b.lead, "music_tempo");
		e["music"] = p_path;
		e["value"] = m.tempo;
		e["ramp"] = 0.0;
	}
	if (!m.playing) {
		return;
	}
	Dictionary &e = b.put(b.lead, "music_play");
	e["music"] = p_path;
	if (!m.initial.is_empty()) {
		e["value"] = m.initial;
	}
	const uint64_t since = m.changed ? m.changed : m.start;
	if (since < b.lead) {
		e["skip"] = double(b.lead - since) * 1e-6;
	}
	const Array k = m.params.keys();
	for (int64_t i = 0; i < k.size(); i++) {
		Dictionary &p = b.put(b.lead, "music_param");
		p["music"] = p_path;
		p["input"] = k[i];
		p["value"] = m.params[k[i]];
	}
	if (m.changed || m.tempo > 0.0) {
		b.notes.push_back(p_path.get_file() + String(" was already playing and had changed since it started: the replay has its state, but it can be on another bar."));
	}
}

// The window as a capture (format 2) with the state in force at its start.
Dictionary build_capture(Builder &b, Dictionary &r_flag) {
	const Record &r = b.r;
	const size_t n = r.events.size();
	auto each = [&](auto p_fn) {
		for (size_t i = 0; i < r.count; i++) {
			p_fn(r.events[(r.head + n - r.count + i) % n]);
		}
	};
	// Where the replay starts: the first of the sounds in the window, as far
	// back as the ring reaches.
	const uint64_t reach = std::max(r.complete_from, b.now > HISTORY_USEC ? std::max(r.started, b.now - HISTORY_USEC) : r.started);
	b.lead = b.from;
	for (const Alive &a : b.alive) {
		b.lead = std::min(b.lead, std::max(reach, a.v->start));
	}
	{
		std::map<String, MusicRec> music = r.music_base;
		each([&](const Event &e) {
			if (e.kind == Kind::MUSIC && e.usec <= b.from) {
				apply_music(music, e);
			}
		});
		for (const auto &kv : music) {
			if (kv.second.playing) {
				b.lead = std::min(b.lead, std::max(reach, kv.second.start));
			}
		}
	}

	// States: the base, then every change before the start.
	Dictionary states = r.states_base.duplicate();
	Dictionary globals = r.globals_base.duplicate();
	std::map<String, MusicRec> music = r.music_base;
	std::set<String> musics;
	each([&](const Event &e) {
		if (e.usec >= b.lead) {
			return;
		}
		if (e.kind == Kind::STATE) {
			states[e.name] = e.value;
		} else if (e.kind == Kind::GLOBAL) {
			globals[e.name] = e.value;
		} else if (e.kind == Kind::MUSIC) {
			apply_music(music, e);
		}
	});
	for (const auto &kv : music) {
		put_music_start(b, kv.first, kv.second);
		if (kv.second.playing) {
			musics.insert(kv.first);
		}
	}

	// The listener and the objects the sounds are on, then their movement.
	Dictionary listener;
	auto listener_fields = [](const ListenerMove &m, Dictionary &r_d) {
		r_d["position"] = vec3(m.v[0]);
		r_d["right"] = vec3(m.v[1]);
		r_d["up"] = vec3(m.v[2]);
		r_d["back"] = vec3(m.v[3]);
	};
	ListenerMove ears = r.listener_base;
	std::vector<ListenerMove> turns;
	const size_t ln = r.listener.size();
	for (size_t i = 0; i < r.listener_count; i++) {
		const ListenerMove &m = r.listener[(r.listener_head + ln - r.listener_count + i) % ln];
		if (m.usec <= b.lead || ears.usec == 0) {
			ears = m;
		} else {
			turns.push_back(m);
		}
	}
	if (ears.usec) {
		listener_fields(ears, listener);
	}
	std::set<uint64_t> wanted;
	for (const Alive &a : b.alive) {
		if (a.v->object) {
			wanted.insert(a.v->object);
		}
	}
	std::map<uint64_t, Move> where;
	for (uint64_t o : wanted) {
		auto it = r.move_base.find(o);
		if (it != r.move_base.end()) {
			where[o] = it->second;
		}
	}
	std::vector<Move> path;
	const size_t mn = r.moves.size();
	for (size_t i = 0; i < r.move_count; i++) {
		const Move &m = r.moves[(r.move_head + mn - r.move_count + i) % mn];
		if (!wanted.count(m.object)) {
			continue;
		}
		if (m.usec <= b.lead) {
			where[m.object] = m;
		} else {
			path.push_back(m);
		}
	}
	auto put_move = [&](const Move &m, uint64_t p_usec) {
		Dictionary &e = b.put(p_usec, "transform");
		e[b.k_object] = b.object_number(m.object);
		e[b.k_position] = vec3(m.position);
	};
	for (const auto &kv : where) {
		put_move(kv.second, b.lead);
	}

	// Everything else in time order. Positions come before the sounds that
	// start on the same frame.
	for (const Move &m : path) {
		put_move(m, m.usec);
	}
	for (const ListenerMove &m : turns) {
		listener_fields(m, b.put(m.usec, "listener"));
	}
	std::map<int64_t, const Alive *> by_id;
	std::set<int64_t> stopped;
	for (const Alive &a : b.alive) {
		if (String(a.trace.get("state", "")) == String("refused")) {
			continue; // listed, but it never sounded
		}
		by_id[a.v->id] = &a;
		put_voice_start(b, a);
	}
	each([&](const Event &e) {
		if (e.usec < b.lead) {
			return;
		}
		if (e.kind == Kind::STATE) {
			Dictionary &d = b.put(e.usec, "state");
			d["group"] = e.name;
			d["value"] = e.value;
		} else if (e.kind == Kind::GLOBAL) {
			Dictionary &d = b.put(e.usec, "global");
			d["name"] = e.name;
			d["value"] = e.value;
		} else if (e.kind == Kind::MUSIC) {
			Dictionary &d = b.put(e.usec, e.music_kind);
			d["music"] = e.name;
			if (!e.input.is_empty()) {
				d["input"] = e.input;
			}
			if (e.value.get_type() != Variant::NIL) {
				d["value"] = e.value;
			}
			if (String(e.music_kind) == String("music_tempo")) {
				d["ramp"] = e.ramp;
			}
			musics.insert(e.name);
		} else if (e.kind == Kind::GRAPH_FIRE) {
			for (const Alive &a : b.alive) {
				if (a.v->graph == e.name && by_id.count(a.v->id) && a.v->start <= e.usec && a.end >= e.usec) {
					Dictionary &d = b.put(e.usec, "fire");
					d["graph"] = e.name;
					d["voice"] = a.v->id;
					d["input"] = e.input;
					d["value"] = true;
				}
			}
		} else {
			auto it = by_id.find(e.voice);
			if (it == by_id.end()) {
				return;
			}
			Dictionary &d = b.put(e.usec, e.kind == Kind::SET ? b.kind_set : String(e.kind == Kind::FIRE ? "fire" : "stop"));
			d[b.k_graph] = it->second->v->graph;
			d[b.k_voice] = e.voice;
			if (e.kind != Kind::STOP) {
				d[b.k_input] = e.input;
			} else {
				stopped.insert(e.voice);
			}
			d[b.k_value] = e.value;
		}
	});
	// A player that stopped, or a voice another one took: cut where it was cut.
	for (const Alive &a : b.alive) {
		const String state = a.trace.get("state", "");
		if (!a.playing && state != String("ended") && by_id.count(a.v->id) && !stopped.count(a.v->id)) {
			Dictionary &d = b.put(a.end, "stop");
			d["graph"] = a.v->graph;
			d["voice"] = a.v->id;
			d["value"] = 0.0;
		}
	}
	// The renderer sorts by frame and keeps this order within one.
	std::stable_sort(b.events.begin(), b.events.end(), [](const auto &x, const auto &y) { return x.first < y.first; });
	Array events;
	for (const auto &e : b.events) {
		events.push_back(e.second);
	}

	Dictionary graphs, music_texts;
	for (const Alive &a : b.alive) {
		if (!graphs.has(a.v->graph)) {
			auto patch = b.shot.patched.find(a.v->graph);
			const String text = patch != b.shot.patched.end() ? patch->second : FileAccess::get_file_as_string(a.v->graph);
			if (!text.is_empty()) {
				graphs[a.v->graph] = text;
			}
		}
	}
	for (const String &m : musics) {
		const String text = FileAccess::get_file_as_string(m);
		if (!text.is_empty()) {
			music_texts[m] = text;
		}
	}
	Dictionary c;
	c["format"] = "wavegraph_capture";
	c["version"] = 2;
	c["rate"] = b.rate;
	c["started_unix"] = b.shot.unix_time - double(b.now - b.lead) * 1e-6;
	c["duration"] = double(b.now - b.lead) * 1e-6;
	c["lead_in"] = double(b.from - b.lead) * 1e-6; // the window starts this far in
	c["dropped"] = 0;
	c["states"] = states;
	c["globals"] = globals;
	if (!b.shot.states_file.empty()) {
		c["states_file"] = String::utf8(b.shot.states_file.c_str());
	}
	if (!listener.is_empty()) {
		c["listener"] = listener;
	}
	c["graphs"] = graphs;
	c["musics"] = music_texts;
	c["events"] = events;

	// What plays now, for the list.
	music = r.music_base;
	each([&](const Event &e) {
		if (e.kind == Kind::MUSIC) {
			apply_music(music, e);
		}
	});
	Array playing;
	for (const auto &kv : music) {
		if (!kv.second.playing) {
			continue;
		}
		Dictionary m;
		m["music"] = kv.first;
		m["state"] = kv.second.initial;
		m["seconds"] = double(b.now - kv.second.start) * 1e-6;
		m["start"] = b.at(kv.second.start);
		playing.push_back(m);
	}
	r_flag["musics"] = playing;
	return c;
}

Array build_voices(Builder &b) {
	Array out;
	for (const Alive &a : b.alive) {
		const VoiceRec &v = *a.v;
		const Dictionary &t = a.trace;
		Dictionary d;
		d["graph"] = v.graph;
		d["voice"] = v.id;
		d["trace"] = v.trace;
		d["source"] = v.handle ? "server" : "player";
		d["state"] = t.get("state", "");
		d["playing"] = a.playing;
		d["start"] = b.at(v.start);
		d["end"] = b.at(a.end);
		d["clip"] = t.get("clip", "");
		d["pitch_semitones"] = t.get("pitch_semitones", 0.0);
		d["category"] = t.get("category", "");
		d["priority"] = t.get("priority", 0);
		d["reason"] = t.get("reason", "");
		// Level: at the output of the voice; loudness: with the distance gain
		// WaveGraphServer applies (a player's own volume isn't known here).
		const double peak = t.get("peak", 0.0);
		const double level = a.playing ? double(t.get("level", peak)) : peak;
		double gain = 1.0;
		if (v.handle) {
			auto s = b.shot.sounds.find(v.handle);
			auto was = b.shot.owners.find(v.handle);
			if (s != b.shot.sounds.end()) {
				gain = s->second.gain;
				d["object"] = s->second.object;
				d["object_kind"] = s->second.kind;
				d["bus"] = s->second.bus;
				if (String(s->second.kind) != String("none")) {
					d["distance"] = s->second.distance;
				}
			} else if (was != b.shot.owners.end()) {
				d["object"] = was->second;
			}
			auto p = b.r.move_last.find(v.object);
			if (v.object && p != b.r.move_last.end()) {
				d["position"] = vec3(p->second.position);
			}
		}
		d["peak_db"] = db(peak);
		d["level_db"] = db(level);
		d["loudness_db"] = db(level * gain);
		// Inputs: the trace has the first eight; the writes the game made fill the rest.
		Dictionary at_start = v.params.duplicate();
		at_start.merge(Dictionary(t.get("inputs_start", Dictionary())), true);
		Dictionary at_flag = v.last.duplicate();
		at_flag.merge(Dictionary(t.get("inputs_now", Dictionary())), true);
		d["inputs_start"] = at_start;
		d["inputs"] = at_flag;
		// Can this voice be played again exactly?
		String why;
		if (!t.has("level")) {
			why = "the game's WaveGraph runtime is too old to report the random seed";
		} else if (t.has("random") && !bool(Dictionary(t["random"]).get("exact", false))) {
			why = "the graph keeps more shared random state than a flag records";
		} else if (v.start < b.lead) {
			why = "it started before the recording reaches back";
		}
		if (t.has("random")) {
			d["random"] = t["random"];
			d["seed"] = Dictionary(t["random"]).get("seed", "");
		}
		d["exact"] = why.is_empty();
		d["why"] = why;
		out.push_back(d);
	}
	return out;
}

// The flag's message. Any thread: it only reads p_shot.
std::string write_flag(const Shot &p_shot, int64_t &r_sounds) {
	Dictionary f;
	Builder b{ p_shot, p_shot.r, p_shot.now, 0, 0, p_shot.rate };
	b.from = std::max(b.r.started, b.now > WINDOW_USEC ? b.now - WINDOW_USEC : 0);
	f["version"] = FLAG_VERSION;
	f["id"] = p_shot.id;
	f["unix"] = p_shot.unix_time;
	f["game_time"] = double(b.now) * 1e-6;
	f["window"] = double(b.now - b.from) * 1e-6;
	f["note"] = p_shot.note;
	f["source"] = p_shot.source;
	find_alive(b);
	const Dictionary capture = build_capture(b, f);
	const Array list = build_voices(b);
	r_sounds = list.size();
	f["voices"] = list;
	f["recording"] = capture;
	f["notes"] = b.notes;
	Dictionary states, globals;
	const Variant s = wgb::decode(p_shot.states.c_str());
	if (s.get_type() == Variant::DICTIONARY) {
		const Dictionary groups = Dictionary(s).get("groups", Dictionary());
		const Array gk = groups.keys();
		for (int64_t i = 0; i < gk.size(); i++) {
			const String v = Dictionary(groups[gk[i]]).get("state", "");
			if (!v.is_empty()) {
				states[gk[i]] = v;
			}
		}
		const Dictionary params = Dictionary(s).get("parameters", Dictionary());
		const Array pk = params.keys();
		for (int64_t i = 0; i < pk.size(); i++) {
			globals[pk[i]] = Dictionary(params[pk[i]]).get("value", 0.0);
		}
	}
	f["states"] = states;
	f["globals"] = globals;
	Dictionary m;
	m["type"] = "flag";
	m["flag"] = f;
	return live_server::message_line(m);
}

// What the window can need of the record (g_mutex held). Dictionaries the
// record goes on changing are duplicated; strings and values are shared, which
// is safe between threads.
void copy_record(const Record &p_from, Shot &r_shot) {
	Record &to = r_shot.r;
	const uint64_t from = r_shot.now > WINDOW_USEC ? r_shot.now - WINDOW_USEC : 0;
	to.started = p_from.started;
	to.complete_from = p_from.complete_from;
	std::set<uint64_t> objects;
	std::vector<bool> wanted(size_t(p_from.next_voice), false);
	for (const auto &kv : p_from.voices) {
		if (kv.second.ended && kv.second.ended < from) {
			continue;
		}
		VoiceRec &v = to.voices.emplace_hint(to.voices.end(), kv.first, kv.second)->second;
		v.params = v.params.duplicate();
		v.settings = v.settings.duplicate(true);
		v.folded = v.folded.duplicate();
		v.last = v.last.duplicate();
		wanted[size_t(v.id)] = true;
		if (v.object) {
			objects.insert(v.object);
		}
	}
	const size_t n = p_from.events.size();
	to.events.reserve(p_from.count);
	for (size_t i = 0; i < p_from.count; i++) {
		const Event &e = p_from.events[(p_from.head + n - p_from.count + i) % n];
		if (e.voice == 0 || wanted[size_t(e.voice)]) {
			to.events.push_back(e);
		}
	}
	to.count = to.events.size();
	const size_t mn = p_from.moves.size();
	uint64_t last_object = 0;
	bool last_wanted = false;
	for (size_t i = 0; i < p_from.move_count; i++) {
		const Move &m = p_from.moves[(p_from.move_head + mn - p_from.move_count + i) % mn];
		if (m.object != last_object) {
			last_object = m.object;
			last_wanted = objects.count(m.object) != 0;
		}
		if (last_wanted) {
			to.moves.push_back(m);
		}
	}
	to.move_count = to.moves.size();
	for (uint64_t o : objects) {
		auto base = p_from.move_base.find(o);
		if (base != p_from.move_base.end()) {
			to.move_base[o] = base->second;
		}
		auto last = p_from.move_last.find(o);
		if (last != p_from.move_last.end()) {
			to.move_last[o] = last->second;
		}
	}
	const size_t ln = p_from.listener.size();
	to.listener.reserve(p_from.listener_count);
	for (size_t i = 0; i < p_from.listener_count; i++) {
		to.listener.push_back(p_from.listener[(p_from.listener_head + ln - p_from.listener_count + i) % ln]);
	}
	to.listener_count = to.listener.size();
	to.listener_base = p_from.listener_base;
	to.states_base = p_from.states_base.duplicate();
	to.globals_base = p_from.globals_base.duplicate();
	to.music_base = p_from.music_base;
	for (auto &kv : to.music_base) {
		kv.second.params = kv.second.params.duplicate();
	}
}

// A flag whose sounds' details are still being asked for. The runtime writes a
// voice's in about 15 us and a graph keeps 256 voices, so all of them in one
// frame would show in a busy game.
constexpr int64_t TRACE_KEPT = 256; // voices a graph keeps
constexpr int64_t TRACE_PIECE = 16;
constexpr uint64_t TRACE_BUDGET_USEC = 1500; // per frame
struct Gathering {
	std::unique_ptr<Shot> shot;
	struct Ask {
		String name;
		Ref<WaveGraph> graph;
		int64_t next = INT64_MAX, end = 0; // trace ids
	};
	std::vector<Ask> asks;
};
std::deque<Gathering> *g_gathering = nullptr; // main thread

// What only the runtime and the server know, on the main thread. The runtime's
// texts are parsed later.
void ask_runtime(Gathering &r_gathering) {
	Shot &r_shot = *r_gathering.shot;
	ResourceLoader *loader = ResourceLoader::get_singleton();
	WaveGraphServer *server = WaveGraphServer::get_singleton();
	wgb::Text text;
	std::map<String, size_t> asked; // into asks
	for (const auto &kv : r_shot.r.voices) {
		const VoiceRec &v = kv.second;
		auto ask = asked.find(v.graph);
		if (ask == asked.end()) {
			ask = asked.emplace(v.graph, r_gathering.asks.size()).first;
			Gathering::Ask a;
			a.name = v.graph;
			a.graph = loader && loader->has_cached(v.graph) ? Ref<WaveGraph>(loader->get_cached_ref(v.graph)) : Ref<WaveGraph>();
			r_gathering.asks.push_back(a);
			String patch;
			if (live_link::patched_text(v.graph, patch)) {
				r_shot.patched[v.graph] = patch;
			}
		}
		if (v.trace >= 0) {
			Gathering::Ask &a = r_gathering.asks[ask->second];
			a.end = std::max(a.end, v.trace + 1);
			a.next = std::max(std::min(a.next, v.trace), a.end - TRACE_KEPT);
		}
		if (v.handle && server) {
			WaveGraphServer::SoundInfo info;
			if (server->get_sound_info(v.handle, info)) {
				r_shot.sounds[v.handle] = info;
			} else {
				r_shot.owners[v.handle] = server->owner_of(v.graph, v.trace);
			}
		}
	}
	wgapi.wg_states_snapshot(wgb::rt(), text.get());
	r_shot.states = text.c_str();
	wgapi.wg_states_save(wgb::rt(), text.get());
	r_shot.states_file = text.c_str();
}

// The writer thread: started by the first flag, joined when Live Link stops.
struct Written {
	std::string line;
	int64_t sounds = 0;
};

struct Writer {
	std::mutex mutex;
	std::condition_variable wake, idle;
	std::deque<std::unique_ptr<Shot>> shots;
	std::vector<Written> done;
	bool busy = false;
	bool quit = false;
	std::thread thread;
};
Writer *g_writer = nullptr; // the pointer: main thread only

void write_loop(Writer *w) {
	std::unique_lock<std::mutex> lock(w->mutex);
	while (true) {
		w->wake.wait(lock, [w]() { return w->quit || !w->shots.empty(); });
		if (w->quit) {
			return;
		}
		std::unique_ptr<Shot> shot = std::move(w->shots.front());
		w->shots.pop_front();
		w->busy = true;
		lock.unlock();
		Written out;
		out.line = write_flag(*shot, out.sounds);
		shot.reset(); // thousands of small things: here, not on the main thread
		lock.lock();
		w->done.push_back(std::move(out));
		w->busy = false;
		w->idle.notify_all();
	}
}

size_t flags_waiting() { // for their message
	size_t n = g_gathering ? g_gathering->size() : 0;
	if (g_writer) {
		std::lock_guard<std::mutex> lock(g_writer->mutex);
		n += g_writer->shots.size();
	}
	return n;
}

void write_later(std::unique_ptr<Shot> p_shot) {
	if (!g_writer) {
		g_writer = new Writer();
		g_writer->thread = std::thread(write_loop, g_writer);
	}
	{
		std::lock_guard<std::mutex> lock(g_writer->mutex);
		g_writer->shots.push_back(std::move(p_shot));
	}
	g_writer->wake.notify_one();
}

// Main thread: the next details the waiting flags need; p_all: every one now.
void gather(bool p_all) {
	const uint64_t until = now_usec() + TRACE_BUDGET_USEC;
	while (g_gathering && !g_gathering->empty()) {
		Gathering &g = g_gathering->front();
		while (!g.asks.empty()) {
			Gathering::Ask &a = g.asks.back();
			if (a.graph.is_null() || a.next >= a.end) {
				g.asks.pop_back();
				continue;
			}
			if (!p_all && now_usec() >= until) {
				return;
			}
			const int64_t n = std::min(TRACE_PIECE, a.end - a.next);
			g.shot->traces[a.name].push_back(a.graph->get_voice_trace_text(a.next, n));
			a.next += n;
		}
		write_later(std::move(g.shot));
		g_gathering->pop_front();
	}
}

void wait_for_writer() {
	if (g_writer) {
		Writer *w = g_writer;
		std::unique_lock<std::mutex> lock(w->mutex);
		w->idle.wait(lock, [w]() { return w->shots.empty() && !w->busy; });
	}
}

void stop_writer() {
	delete g_gathering;
	g_gathering = nullptr;
	if (g_writer) {
		{
			std::lock_guard<std::mutex> lock(g_writer->mutex);
			g_writer->quit = true;
		}
		g_writer->wake.notify_one();
		g_writer->thread.join();
		delete g_writer;
		g_writer = nullptr;
	}
}

// Main thread: finished flags go to Studio, or wait for it.
void deliver() {
	if (!g_pending) {
		return;
	}
	while (!g_pending->empty() && live_server::send_flag(g_pending->front())) {
		g_pending->pop_front();
	}
	if (!g_writer) {
		return;
	}
	std::vector<Written> done;
	{
		std::unique_lock<std::mutex> lock(g_writer->mutex, std::try_to_lock);
		if (!lock.owns_lock()) {
			return; // next frame
		}
		done.swap(g_writer->done);
	}
	for (Written &w : done) {
		const bool sent = live_server::send_flag(w.line);
		if (!sent) {
			g_pending->push_back(std::move(w.line));
			while (g_pending->size() > PENDING_MAX) {
				g_pending->pop_front();
				g_lost_flags++;
			}
		}
		UtilityFunctions::print(String("WaveGraph: moment flagged, ") + String::num_int64(w.sounds) + String(w.sounds == 1 ? " sound" : " sounds") + String(sent ? ", sent to Studio" : ", kept until WaveGraph Studio connects"));
	}
}

} // namespace

// --- Settings, start and stop ------------------------------------------------------

void register_settings() {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return;
	}
	auto add = [ps](const char *p_name, const Variant &p_default, Variant::Type p_type, const char *p_hint) {
		if (!ps->has_setting(p_name)) {
			ps->set_setting(p_name, p_default);
		}
		ps->set_initial_value(p_name, p_default);
		Dictionary info;
		info["name"] = p_name;
		info["type"] = p_type;
		info["hint"] = PROPERTY_HINT_PLACEHOLDER_TEXT;
		info["hint_string"] = p_hint;
		ps->add_property_info(info);
	};
	add(SETTING_ON, true, Variant::BOOL, "");
	add(SETTING_KEY, "F8", Variant::STRING, "F8, Ctrl+F8, ... Empty: no key");
}

void start() {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps || !bool(ps->get_setting(SETTING_ON, true)) || !wgb::runtime_loaded()) {
		return;
	}
	if (!g_key_name) {
		g_key_name = memnew(String);
	}
	*g_key_name = String(ps->get_setting(SETTING_KEY, "F8")).strip_edges();
	OS *os = OS::get_singleton();
	g_key = g_key_name->is_empty() ? 0 : uint32_t(os->find_keycode_from_string(*g_key_name));
	EngineDebugger *dbg = EngineDebugger::get_singleton();
	if ((g_key & uint32_t(KEY_CODE_MASK)) == uint32_t(KEY_F8) && dbg && dbg->is_active()) {
		// A game run from the Godot editor quits on F8, whatever the modifiers.
		g_key = uint32_t(KEY_F9);
		*g_key_name = "F9";
	}
	if (!g_key_name->is_empty() && (g_key & uint32_t(KEY_CODE_MASK)) == 0) {
		UtilityFunctions::push_warning(String("WaveGraph: \"") + *g_key_name + String("\" in ") + SETTING_KEY + String(" isn't a key; WaveGraph.flag_moment() still works."));
		*g_key_name = String();
		g_key = 0;
	}
	g_key_down = false;
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		delete g_record;
		g_record = new Record();
		g_record->events.resize(EVENTS);
		g_record->moves.resize(MOVES);
		g_record->listener.resize(LISTENER_MOVES);
		g_record->started = now_usec();
		g_record->complete_from = g_record->started;
		if (!g_pending) {
			g_pending = new std::deque<std::string>();
		}
		wgb::Text snap;
		wgapi.wg_states_snapshot(wgb::rt(), snap.get());
		const Variant v = wgb::decode(snap.c_str());
		if (v.get_type() == Variant::DICTIONARY) {
			const Dictionary d = v;
			const Dictionary groups = d.get("groups", Dictionary());
			const Array gk = groups.keys();
			for (int64_t i = 0; i < gk.size(); i++) {
				const String s = Dictionary(groups[gk[i]]).get("state", "");
				if (!s.is_empty()) {
					g_record->states_base[gk[i]] = s;
				}
			}
			const Dictionary params = d.get("parameters", Dictionary());
			const Array pk = params.keys();
			for (int64_t i = 0; i < pk.size(); i++) {
				g_record->globals_base[pk[i]] = Dictionary(params[pk[i]]).get("value", 0.0);
			}
		}
	}
	g_rolling.store(true);
	if (g_key) {
		UtilityFunctions::print(String("WaveGraph Live Link: press ") + *g_key_name + String(" when something sounds wrong"));
	}
}

void stop() {
	g_rolling.store(false);
	stop_writer();
	std::lock_guard<std::mutex> lock(g_mutex);
	delete g_record;
	g_record = nullptr;
	delete g_pending;
	g_pending = nullptr;
	if (g_key_name) {
		memdelete(g_key_name);
		g_key_name = nullptr;
	}
	g_key = 0;
}

void frame() {
	if (!rolling()) {
		return;
	}
	gather(false);
	deliver();
	if (!g_key) {
		return;
	}
	Input *input = Input::get_singleton();
	if (!input) {
		return;
	}
	const uint32_t code = g_key & uint32_t(KEY_CODE_MASK);
	auto held = [&](uint32_t p_mask, Key p_modifier) {
		return !(g_key & p_mask) || input->is_key_pressed(p_modifier);
	};
	const bool down = input->is_key_pressed(Key(code)) && held(uint32_t(KEY_MASK_SHIFT), KEY_SHIFT) && held(uint32_t(KEY_MASK_CTRL), KEY_CTRL) && held(uint32_t(KEY_MASK_ALT), KEY_ALT) && held(uint32_t(KEY_MASK_META), KEY_META);
	if (down && !g_key_down) {
		flag(String(), "key");
	}
	g_key_down = down;
}

String key_name() {
	return g_key && g_key_name ? *g_key_name : String();
}

// --- Hooks ---------------------------------------------------------------------------

void event(const char *p_kind, const Dictionary &p_fields) {
	const String kind = p_kind;
	if (kind == String("transform") || kind == String("listener")) {
		return; // moved() and listener_moved() have them
	}
	if (kind == String("set") || kind == String("fire")) {
		return; // posted_input() has them
	}
	std::lock_guard<std::mutex> lock(g_mutex);
	if (!g_record) {
		return;
	}
	Record &r = *g_record;
	Event e;
	e.usec = now_usec();
	e.value = p_fields.get("value", Variant());
	if (kind == String("post")) {
		trim(r, e.usec);
		VoiceRec &v = add_voice(r, p_fields.get("graph", ""), p_fields.get("trace", -1), p_fields.get("voice", 0));
		v.object = uint64_t(int64_t(p_fields.get("object", 0)));
		v.params = Dictionary(p_fields.get("params", Dictionary())).duplicate();
		v.last = v.params.duplicate();
		v.settings = p_fields.get("settings", Dictionary());
		return;
	}
	if (kind == String("stop")) {
		VoiceRec *v = voice_by_handle(r, p_fields.get("voice", 0));
		if (!v) {
			return;
		}
		e.voice = v->id;
		e.kind = Kind::STOP;
	} else if (kind == String("state")) {
		e.kind = Kind::STATE;
		e.name = p_fields.get("group", "");
	} else if (kind == String("global")) {
		e.kind = Kind::GLOBAL;
		e.name = p_fields.get("name", "");
	} else {
		e.kind = Kind::MUSIC;
		e.music_kind = p_kind;
		e.name = p_fields.get("music", "");
		e.input = p_fields.get("input", "");
		e.ramp = p_fields.get("ramp", 0.0);
		if (e.name.is_empty()) {
			return;
		}
	}
	push(r, std::move(e));
}

void moved(uint64_t p_object, const Vector3 &p_position) {
	std::lock_guard<std::mutex> lock(g_mutex);
	if (!g_record) {
		return;
	}
	Record &r = *g_record;
	const uint64_t now = now_usec();
	auto it = r.move_last.find(p_object);
	if (it != r.move_last.end()) {
		const Move &l = it->second;
		// A sound posted later on an object that stands still finds its last
		// position: it is in the ring or in the base.
		if (now - l.usec < MOVE_EVERY_USEC || Vector3(l.position[0], l.position[1], l.position[2]).distance_squared_to(p_position) < 1e-6f) {
			return;
		}
	}
	Move m;
	m.usec = now;
	m.object = p_object;
	m.position[0] = p_position.x;
	m.position[1] = p_position.y;
	m.position[2] = p_position.z;
	r.move_last[p_object] = m;
	trim(r, now);
	r.moves[r.move_head] = m;
	r.move_head = (r.move_head + 1) % r.moves.size();
	r.move_count++;
}

void listener_moved(const Vector3 &p_position, const Vector3 &p_right, const Vector3 &p_up, const Vector3 &p_back) {
	std::lock_guard<std::mutex> lock(g_mutex);
	if (!g_record) {
		return;
	}
	Record &r = *g_record;
	ListenerMove m;
	m.usec = now_usec();
	m.v[0] = p_position;
	m.v[1] = p_right;
	m.v[2] = p_up;
	m.v[3] = p_back;
	if (r.listener_last.usec) {
		bool same = true;
		for (int i = 0; i < 4; i++) {
			same = same && r.listener_last.v[i].distance_squared_to(m.v[i]) < 1e-6f;
		}
		if (same || m.usec - r.listener_last.usec < MOVE_EVERY_USEC) {
			return;
		}
	}
	r.listener_last = m;
	trim(r, m.usec);
	r.listener[r.listener_head] = m;
	r.listener_head = (r.listener_head + 1) % r.listener.size();
	r.listener_count++;
}

void graph_fired(const String &p_graph, const String &p_input) {
	std::lock_guard<std::mutex> lock(g_mutex);
	if (!g_record || p_graph.is_empty()) {
		return;
	}
	Event e;
	e.usec = now_usec();
	e.kind = Kind::GRAPH_FIRE;
	e.name = p_graph;
	e.input = p_input;
	push(*g_record, std::move(e));
}

void posted_input(int64_t p_handle, const String &p_input, const Variant &p_value, bool p_fire) {
	std::lock_guard<std::mutex> lock(g_mutex);
	if (!g_record) {
		return;
	}
	VoiceRec *v = voice_by_handle(*g_record, p_handle);
	if (!v || (!p_fire && !note_value(*v, p_input, p_value))) {
		return;
	}
	Event e;
	e.usec = now_usec();
	e.kind = p_fire ? Kind::FIRE : Kind::SET;
	e.voice = v->id;
	e.input = p_input;
	e.value = p_value;
	push(*g_record, std::move(e));
}

void posted_ended(int64_t p_handle) {
	std::lock_guard<std::mutex> lock(g_mutex);
	if (g_record) {
		if (VoiceRec *v = voice_by_handle(*g_record, p_handle)) {
			v->ended = now_usec();
		}
	}
}

void player_created(const String &p_graph, int64_t p_trace) {
	std::lock_guard<std::mutex> lock(g_mutex);
	if (!g_record || p_graph.is_empty() || p_trace < 0) {
		return;
	}
	trim(*g_record, now_usec());
	add_voice(*g_record, p_graph, p_trace, 0);
}

void player_input(const String &p_graph, int64_t p_trace, const String &p_input, const Variant &p_value, bool p_fire, bool p_playing) {
	std::lock_guard<std::mutex> lock(g_mutex);
	if (!g_record) {
		return;
	}
	Record &r = *g_record;
	auto t = r.by_trace.find({ p_graph, p_trace });
	auto it = t == r.by_trace.end() ? r.voices.end() : r.voices.find(t->second);
	if (it == r.voices.end()) {
		return;
	}
	VoiceRec &v = it->second;
	if (!p_playing) {
		if (!p_fire) {
			v.params[p_input] = p_value;
			v.last[p_input] = p_value;
		}
		v.start = now_usec(); // it hasn't started yet
		return;
	}
	if (!p_fire && !note_value(v, p_input, p_value)) {
		return;
	}
	Event e;
	e.usec = now_usec();
	e.kind = p_fire ? Kind::FIRE : Kind::SET;
	e.voice = v.id;
	e.input = p_input;
	e.value = p_fire ? Variant(true) : p_value;
	push(r, std::move(e));
}

void player_ended(const String &p_graph, int64_t p_trace) {
	// A playback can be freed where waiting is not allowed; its end is then
	// read from the voice's own record.
	std::unique_lock<std::mutex> lock(g_mutex, std::try_to_lock);
	if (!lock.owns_lock() || !g_record) {
		return;
	}
	auto t = g_record->by_trace.find({ p_graph, p_trace });
	if (t == g_record->by_trace.end()) {
		return;
	}
	auto v = g_record->voices.find(t->second);
	if (v != g_record->voices.end()) {
		v->second.ended = now_usec();
	}
}

// --- Flags ---------------------------------------------------------------------------

int64_t flag(const String &p_note, const String &p_source) {
	OS *os = OS::get_singleton();
	ERR_FAIL_COND_V_MSG(!os || os->get_thread_caller_id() != os->get_main_thread_id(), 0, "WaveGraph.flag_moment: call it on the main thread.");
	if (!rolling()) {
		return 0;
	}
	if (flags_waiting() >= PENDING_MAX) {
		UtilityFunctions::push_warning("WaveGraph: this moment wasn't flagged, because the last ones are still being written.");
		return 0;
	}
	Gathering gathering;
	gathering.shot = std::make_unique<Shot>();
	Shot *shot = gathering.shot.get();
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		if (!g_record) {
			return 0;
		}
		AudioServer *as = AudioServer::get_singleton();
		shot->now = now_usec();
		shot->rate = as ? double(as->get_mix_rate()) : 48000.0;
		shot->unix_time = Time::get_singleton()->get_unix_time_from_system();
		shot->note = p_note.left(500);
		shot->source = p_source;
		trim(*g_record, shot->now);
		copy_record(*g_record, *shot);
	}
	ask_runtime(gathering);
	const int64_t id = shot->id = g_next_flag++;
	if (!g_gathering) {
		g_gathering = new std::deque<Gathering>();
	}
	g_gathering->push_back(std::move(gathering));
	return id;
}

Dictionary watch(bool p_take) {
	Dictionary d;
	d["version"] = FLAG_VERSION;
	d["recording"] = rolling();
	d["key"] = key_name();
	d["window"] = double(WINDOW_USEC) * 1e-6;
	Array waiting;
	if (p_take) {
		gather(true);
		wait_for_writer();
		deliver();
		if (g_pending) {
			for (const std::string &line : *g_pending) {
				const Variant m = JSON::parse_string(String::utf8(line.data(), int64_t(line.size())));
				if (m.get_type() == Variant::DICTIONARY) {
					waiting.push_back(Dictionary(m).get("flag", Dictionary()));
				}
			}
			g_pending->clear();
		}
	}
	d["flags"] = waiting;
	d["lost"] = g_lost_flags;
	g_lost_flags = 0;
	return d;
}

} // namespace live_flag
} // namespace godot

// ---------------------------------------------------------------------------
// WaveGraph's static entry point

int64_t WaveGraph::flag_moment(const String &p_note) {
	return live_flag::flag(p_note, "game");
}
