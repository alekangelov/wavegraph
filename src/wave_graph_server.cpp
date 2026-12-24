// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — WaveGraphServer: sounds posted on game objects,
// mixed by the runtime's voice mixers into one player per bus.

#include "wave_graph_server.h"

#include "audit.h"
#include "live_link.h"

#include <godot_cpp/classes/audio_listener2d.hpp>
#include <godot_cpp/classes/audio_listener3d.hpp>
#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/camera2d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/node2d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace {

// post() applies its parameters before the voice exists for a capture; it
// records them with the post instead.
bool g_recording_post = false;

Array vec3_array(const Vector3 &p_v) {
	Array a;
	a.push_back(double(p_v.x));
	a.push_back(double(p_v.y));
	a.push_back(double(p_v.z));
	return a;
}

} // namespace

namespace {

constexpr int32_t MIXER_CAPACITY = 4096;
constexpr int32_t MIXER_MAX_FRAMES = 1024;
constexpr size_t TRACE_HISTORY = 2048;

void put3(float *r_out, const Vector3 &p_v) {
	r_out[0] = float(p_v.x);
	r_out[1] = float(p_v.y);
	r_out[2] = float(p_v.z);
}

// A 2D position in the 3D frame the runtime measures in, in metres: x right,
// screen up (-y) ahead (like WaveGraphEmitter2D).
Vector3 flat(const Vector2 &p_v, float p_pixels_per_meter) {
	return Vector3(p_v.x, 0.0f, p_v.y) / std::max(p_pixels_per_meter, 1e-3f);
}

double to_input_value(wg_voice *p_voice, int32_t p_index, const Variant &p_value) {
	const int32_t type = wgapi.wg_voice_input_type(p_voice, p_index);
	if (p_value.get_type() == Variant::BOOL || type == WG_INPUT_TRIGGER || type == WG_INPUT_BOOL) {
		return bool(p_value) ? 1.0 : 0.0;
	}
	return double(p_value);
}

} // namespace

// ---------------------------------------------------------------------------
// The bus output stream

WaveGraphVoiceMixerRef::~WaveGraphVoiceMixerRef() {
	if (mixer && wgb::runtime_loaded()) {
		wgapi.wg_voice_mixer_destroy(mixer);
	}
}

int32_t WaveGraphServerPlayback::_mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) {
	wgb::AuditScope audit;
	if (!mixer) {
		std::fill_n(reinterpret_cast<float *>(p_buffer), size_t(p_frames) * 2, 0.0f);
		return p_frames;
	}
	return wgapi.wg_voice_mixer_mix(mixer->mixer, reinterpret_cast<float *>(p_buffer), p_frames, p_rate_scale);
}

Ref<AudioStreamPlayback> WaveGraphServerStream::_instantiate_playback() const {
	Ref<WaveGraphServerPlayback> pb;
	pb.instantiate();
	pb->mixer = mixer;
	return pb;
}

// ---------------------------------------------------------------------------
// WaveGraphServer

WaveGraphServer *WaveGraphServer::singleton = nullptr;

WaveGraphServer::WaveGraphServer() {
	// The first one is the engine's (register_types); the editor's doc
	// generator instantiates every class and must not take its place.
	if (!singleton) {
		singleton = this;
	}
	defaults_2d.attenuation = WG_ATTENUATION_LINEAR;
	defaults_2d.unit_size = 1.0f;
	defaults_2d.max_distance = 2000.0f / pixels_per_meter; // AudioStreamPlayer2D's 2000 px
	defaults_2d.exponent = 1.0f;
	defaults_2d.max_gain = 1.0f;
	defaults_2d.panning = 0.5f;
}

WaveGraphServer::~WaveGraphServer() {
	if (singleton == this) {
		shutdown();
		singleton = nullptr;
	}
}

void WaveGraphServer::shutdown() {
	emissions.clear();
	objects.clear();
	graph_cache.clear();
	// Each mixer (and the voices still in it) goes with its last holder: here,
	// or the output player's playback if the audio server still has it.
	buses.clear();
}

void WaveGraphServer::_ensure_hooked() {
	if (hooked || !auto_update) {
		return;
	}
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	if (!tree) {
		return;
	}
	tree->connect("process_frame", callable_mp(this, &WaveGraphServer::_on_process_frame));
	if (Window *root = tree->get_root()) {
		root->connect("tree_exiting", callable_mp(this, &WaveGraphServer::_on_tree_exiting), Object::CONNECT_ONE_SHOT);
	}
	hooked = true;
	last_ticks_usec = Time::get_singleton()->get_ticks_usec();
}

void WaveGraphServer::_on_tree_exiting() {
	// The game quits: every sound stops, resources are let go before leak checks.
	stop_everything(0.0);
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	const Callable cb = callable_mp(this, &WaveGraphServer::_on_process_frame);
	if (tree && tree->is_connected("process_frame", cb)) {
		tree->disconnect("process_frame", cb);
	}
	hooked = false;
	graph_cache.clear();
	for (auto &it : emissions) {
		it.second.graph.unref();
	}
	// The bus players stop and let go of their playbacks now, so the audio
	// server holds none of them (nor a voice mixer) once the extension unloads.
	for (std::unique_ptr<BusOut> &b : buses) {
		if (AudioStreamPlayer *p = Object::cast_to<AudioStreamPlayer>(ObjectDB::get_instance(b->player))) {
			p->stop();
			p->set_stream(Ref<AudioStream>());
		}
		b->player = 0;
	}
	output_node = 0;
}

void WaveGraphServer::_on_process_frame() {
	const uint64_t now = Time::get_singleton()->get_ticks_usec();
	const double delta = last_ticks_usec ? double(now - last_ticks_usec) * 1e-6 : 0.0;
	last_ticks_usec = now;
	update(delta);
}

void WaveGraphServer::set_auto_update(bool p_enabled) {
	auto_update = p_enabled;
	if (!p_enabled && hooked) {
		SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
		const Callable cb = callable_mp(this, &WaveGraphServer::_on_process_frame);
		if (tree && tree->is_connected("process_frame", cb)) {
			tree->disconnect("process_frame", cb);
		}
		hooked = false;
	}
}

void WaveGraphServer::set_output_enabled(bool p_enabled) {
	if (p_enabled == output_enabled) {
		return;
	}
	output_enabled = p_enabled;
	if (!p_enabled) {
		// Players go; the mixers stay for mix().
		if (Node *n = Object::cast_to<Node>(ObjectDB::get_instance(output_node))) {
			for (std::unique_ptr<BusOut> &b : buses) {
				if (AudioStreamPlayer *p = Object::cast_to<AudioStreamPlayer>(ObjectDB::get_instance(b->player))) {
					p->stop();
				}
			}
			n->queue_free();
		}
		output_node = 0;
		for (std::unique_ptr<BusOut> &b : buses) {
			b->player = 0;
		}
	} else {
		for (std::unique_ptr<BusOut> &b : buses) {
			_make_player(*b);
		}
	}
}

void WaveGraphServer::_make_player(BusOut &r_out) {
	if (!output_enabled || r_out.player) {
		return;
	}
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	if (!tree || !tree->get_root()) {
		return;
	}
	Node *parent = Object::cast_to<Node>(ObjectDB::get_instance(output_node));
	if (!parent) {
		parent = memnew(Node);
		parent->set_name("WaveGraphServer");
		tree->get_root()->call_deferred("add_child", parent, false, Node::INTERNAL_MODE_BACK);
		output_node = parent->get_instance_id();
	}
	Ref<WaveGraphServerStream> stream;
	stream.instantiate();
	stream->mixer = r_out.ref;
	AudioStreamPlayer *player = memnew(AudioStreamPlayer);
	player->set_name(String("Bus_") + r_out.bus.validate_node_name());
	player->set_stream(stream);
	player->set_bus(r_out.bus);
	player->set_autoplay(true); // starts when it enters the tree
	parent->add_child(player);
	r_out.player = player->get_instance_id();
}

WaveGraphServer::BusOut *WaveGraphServer::_bus_out(const String &p_bus, int32_t &r_index) {
	for (size_t i = 0; i < buses.size(); i++) {
		if (buses[i]->bus == p_bus) {
			r_index = int32_t(i);
			return buses[i].get();
		}
	}
	wg_voice_mixer *m = wgapi.wg_voice_mixer_create(MIXER_CAPACITY, MIXER_MAX_FRAMES);
	ERR_FAIL_NULL_V_MSG(m, nullptr, "WaveGraphServer: the runtime couldn't create a voice mixer.");
	wgapi.wg_voice_mixer_set_occlusion_db(m, occlusion_db);
	if (!voice_threads_set) {
		voice_threads_set = true;
		ProjectSettings *ps = ProjectSettings::get_singleton();
		if (ps->has_setting("wavegraph/mixing/voice_threads")) {
			voice_threads = int32_t(ps->get_setting("wavegraph/mixing/voice_threads"));
		}
	}
	if (voice_threads != 1) {
		wgapi.wg_voice_mixer_set_threads(m, voice_threads);
	}
	auto out = std::make_unique<BusOut>();
	out->bus = p_bus;
	out->mixer = m;
	out->ref = std::make_shared<WaveGraphVoiceMixerRef>(m);
	out->slot_handles.assign(size_t(MIXER_CAPACITY), 0);
	out->batch.reserve(256);
	buses.push_back(std::move(out));
	r_index = int32_t(buses.size() - 1);
	_make_player(*buses.back());
	return buses.back().get();
}

String WaveGraphServer::_bus_for(const Ref<WaveGraph> &p_graph, const String &p_bus) {
	if (!p_bus.is_empty()) {
		return p_bus;
	}
	if (!category_buses_loaded) {
		// The project's mix settings name a bus per category.
		category_buses_loaded = true;
		ProjectSettings *ps = ProjectSettings::get_singleton();
		const String path = ps->has_setting("wavegraph/mixing/settings") ? String(ps->get_setting("wavegraph/mixing/settings")) : String();
		if (!path.is_empty() && ResourceLoader::get_singleton()->exists(path)) {
			Ref<Resource> res = ResourceLoader::get_singleton()->load(path);
			if (res.is_valid()) {
				const Dictionary cats = res->get("categories");
				const Array keys = cats.keys();
				for (int64_t i = 0; i < keys.size(); i++) {
					const Dictionary c = cats[keys[i]];
					const String bus = c.get("bus", "");
					if (!bus.is_empty() && !category_buses.count(String(keys[i]))) {
						category_buses[String(keys[i])] = bus;
					}
				}
			}
		}
	}
	const String category = p_graph.is_valid() ? p_graph->get_category() : String();
	auto it = category_buses.find(category);
	String bus = it != category_buses.end() ? it->second : default_bus;
	if (AudioServer::get_singleton()->get_bus_index(bus) < 0) {
		bus = "Master";
	}
	return bus;
}

Ref<WaveGraph> WaveGraphServer::_resolve(const Variant &p_graph) const {
	if (p_graph.get_type() == Variant::OBJECT) {
		return Ref<WaveGraph>(Object::cast_to<WaveGraph>(p_graph));
	}
	if (p_graph.get_type() == Variant::STRING || p_graph.get_type() == Variant::STRING_NAME) {
		const String path = p_graph;
		auto it = graph_cache.find(path);
		if (it != graph_cache.end()) {
			return it->second;
		}
		Ref<WaveGraph> g = ResourceLoader::get_singleton()->load(path);
		if (g.is_valid()) {
			const_cast<WaveGraphServer *>(this)->graph_cache[path] = g;
		}
		return g;
	}
	return Ref<WaveGraph>();
}

WaveGraphServer::ObjectRec *WaveGraphServer::_object_for(Node *p_node, bool p_create) {
	if (!p_node) {
		return nullptr;
	}
	const uint64_t id = p_node->get_instance_id();
	auto it = objects.find(id);
	if (it != objects.end()) {
		return &it->second;
	}
	if (!p_create) {
		return nullptr;
	}
	ObjectRec rec;
	rec.id = id;
	if (Object::cast_to<Node3D>(p_node)) {
		rec.kind = KIND_3D;
		rec.settings = defaults_3d;
	} else if (Object::cast_to<Node2D>(p_node)) {
		rec.kind = KIND_2D;
		rec.settings = defaults_2d;
	} else {
		rec.kind = KIND_NONE;
		rec.settings = defaults_3d;
	}
	rec.label = p_node->is_inside_tree() ? String(p_node->get_path()) : String(p_node->get_name());
	p_node->connect("tree_exiting", callable_mp(this, &WaveGraphServer::_on_node_exiting).bind(id), Object::CONNECT_ONE_SHOT);
	return &objects.emplace(id, std::move(rec)).first->second;
}

void WaveGraphServer::_on_node_exiting(uint64_t p_id) {
	auto it = objects.find(p_id);
	if (it == objects.end()) {
		return;
	}
	// The object's sounds stop with a short fade; its parameters go.
	const std::vector<int64_t> handles = it->second.handles;
	for (int64_t h : handles) {
		auto e = emissions.find(h);
		if (e != emissions.end()) {
			_stop_emission(e->second, 0.03);
			e->second.object = 0;
		}
	}
	objects.erase(it);
}

void WaveGraphServer::_read_listeners(bool p_force) {
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	const uint64_t frame = Engine::get_singleton()->get_process_frames();
	if (!p_force && frame == listener_frame) {
		return;
	}
	listener_frame = frame;
	Viewport *vp = tree ? tree->get_root() : nullptr;
	// 3D: the override, else the current AudioListener3D, else the camera.
	Transform3D t3;
	Vector2 p2;
	Node *over = Object::cast_to<Node>(ObjectDB::get_instance(listener_override));
	if (Node3D *n = Object::cast_to<Node3D>(over)) {
		t3 = n->get_global_transform();
	} else if (vp) {
		if (AudioListener3D *l = vp->get_audio_listener_3d()) {
			t3 = l->get_global_transform();
		} else if (Camera3D *c = vp->get_camera_3d()) {
			t3 = c->get_global_transform();
		}
	}
	if (Node2D *n = Object::cast_to<Node2D>(over)) {
		p2 = n->get_global_position();
	} else if (vp) {
		AudioListener2D *l = vp->get_audio_listener_2d();
		Camera2D *c = vp->get_camera_2d();
		if (l) {
			p2 = l->get_global_position();
		} else if (c) {
			p2 = c->get_screen_center_position();
		} else {
			p2 = vp->get_canvas_transform().affine_inverse().xform(vp->get_visible_rect().get_center());
		}
	}
	const Basis b = t3.basis.orthonormalized();
	const Vector3 pos3 = t3.origin;
	const Vector3 pos2 = flat(p2, pixels_per_meter);
	const uint64_t ticks = Time::get_singleton()->get_ticks_usec();
	const double delta = double(ticks - listener_ticks) * 1e-6;
	listener_ticks = ticks;
	Vector3 v3, v2;
	if (has_prev_listener && delta > 1e-4) {
		v3 = (pos3 - prev_listener_3d) / delta;
		v2 = (pos2 - prev_listener_2d) / delta;
	}
	prev_listener_3d = pos3;
	prev_listener_2d = pos2;
	has_prev_listener = true;
	put3(listener_3d.position, pos3);
	put3(listener_3d.right, b.get_column(0));
	put3(listener_3d.up, b.get_column(1));
	put3(listener_3d.back, b.get_column(2));
	put3(listener_3d.velocity, v3);
	put3(listener_2d.position, pos2);
	put3(listener_2d.right, Vector3(1, 0, 0));
	put3(listener_2d.up, Vector3(0, 1, 0));
	put3(listener_2d.back, Vector3(0, 0, 1));
	put3(listener_2d.velocity, v2);
}

void WaveGraphServer::_read_object(ObjectRec &r_obj, Node *p_node, float p_delta) {
	Vector3 pos;
	if (r_obj.kind == KIND_3D) {
		pos = static_cast<Node3D *>(p_node)->get_global_position();
	} else if (r_obj.kind == KIND_2D) {
		pos = flat(static_cast<Node2D *>(p_node)->get_global_position(), pixels_per_meter);
	} else {
		return;
	}
	if (r_obj.has_position && p_delta > 0.0f) {
		const Vector3 raw = (pos - r_obj.position) / p_delta;
		// A little smoothing: frame-time jitter shouldn't wobble the approach speed.
		r_obj.velocity = r_obj.velocity.lerp(raw, 1.0f - std::exp(-p_delta / 0.05f));
	} else if (!r_obj.has_position) {
		r_obj.velocity = Vector3();
	}
	r_obj.position = pos;
	r_obj.has_position = true;
}

void WaveGraphServer::_fill_emitter(const ObjectRec *p_obj, wg_emitter &r_e) const {
	const Settings &s = p_obj ? p_obj->settings : defaults_3d;
	r_e.spatial = p_obj && p_obj->kind != KIND_NONE ? 1 : 0;
	if (p_obj) {
		put3(r_e.position, p_obj->position);
		put3(r_e.velocity, p_obj->velocity);
	}
	r_e.volume = s.volume;
	r_e.occlusion = s.occlusion;
	r_e.room = s.room;
	r_e.source = 0;
	r_e.attenuation = s.attenuation;
	r_e.unit_size = s.unit_size;
	r_e.max_distance = s.max_distance;
	r_e.exponent = s.exponent;
	r_e.max_gain = s.max_gain;
	r_e.panning = s.panning;
}

void WaveGraphServer::_apply_param(Emission &r_em, const String &p_name, const Variant &p_value) {
	if (!r_em.voice || !wgapi.wg_voice_is_valid(r_em.voice)) {
		return;
	}
	const CharString name = p_name.utf8();
	const int32_t i = wgapi.wg_voice_find_input(r_em.voice, name.get_data());
	if (i < 0) {
		return;
	}
	if (live_flag::rolling() && !g_recording_post) {
		live_flag::posted_input(r_em.handle, p_name, p_value, wgapi.wg_voice_input_type(r_em.voice, i) == WG_INPUT_TRIGGER);
	}
	if (live_link::recording() && !g_recording_post) {
		Dictionary f;
		f["graph"] = r_em.path;
		f["voice"] = r_em.handle;
		f["input"] = p_name;
		f["value"] = p_value;
		live_link::record_event(wgapi.wg_voice_input_type(r_em.voice, i) == WG_INPUT_TRIGGER ? "fire" : "set", f);
	}
	wgapi.wg_voice_set_input(r_em.voice, i, to_input_value(r_em.voice, i, p_value));
}

// --- Captures (README "Captures"): posts, transforms and the listener -------------

void WaveGraphServer::_record_transform(const ObjectRec &p_obj) {
	Dictionary f;
	f["object"] = int64_t(p_obj.id);
	f["position"] = vec3_array(p_obj.position);
	live_link::record_event("transform", f);
}

void WaveGraphServer::_record_listener() {
	const wg_listener &l = listener_3d;
	const Vector3 pos(l.position[0], l.position[1], l.position[2]);
	const Vector3 right(l.right[0], l.right[1], l.right[2]);
	const Vector3 up(l.up[0], l.up[1], l.up[2]);
	const Vector3 back(l.back[0], l.back[1], l.back[2]);
	if (!live_link::record_listener_moved(pos, right, up, back)) {
		return;
	}
	Dictionary f;
	f["position"] = vec3_array(pos);
	f["right"] = vec3_array(right);
	f["up"] = vec3_array(up);
	f["back"] = vec3_array(back);
	live_link::record_event("listener", f);
}

void WaveGraphServer::_record_post(const Emission &p_em, const ObjectRec *p_obj, const Dictionary &p_params) {
	_record_listener();
	Dictionary params = p_obj ? p_obj->params.duplicate() : Dictionary();
	const Array keys = p_params.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		params[keys[i]] = p_params[keys[i]];
	}
	const bool spatial = p_obj && p_obj->kind != KIND_NONE;
	if (spatial) {
		live_link::record_moved(p_obj->id, p_obj->position);
		if (live_link::recording()) {
			_record_transform(*p_obj);
		}
	}
	const Settings &s = p_obj ? p_obj->settings : defaults_3d;
	Dictionary settings;
	settings["attenuation"] = s.attenuation;
	settings["unit_size"] = s.unit_size;
	settings["max_distance"] = s.max_distance;
	settings["exponent"] = s.exponent;
	settings["max_gain"] = s.max_gain;
	settings["panning"] = s.panning;
	settings["volume"] = s.volume;
	Dictionary f;
	f["graph"] = p_em.path;
	f["voice"] = p_em.handle;
	f["trace"] = p_em.trace_id; // its id in WaveGraph.get_voice_trace()
	if (spatial) {
		f["object"] = int64_t(p_obj->id);
	}
	if (!params.is_empty()) {
		f["params"] = params;
	}
	f["settings"] = settings;
	live_link::record_event("post", f);
}

int64_t WaveGraphServer::post(const Variant &p_graph, Node *p_node, const Dictionary &p_params, const String &p_bus) {
	ERR_FAIL_COND_V_MSG(!wgb::runtime_loaded(), 0, "WaveGraphServer: the runtime isn't loaded.");
	const Ref<WaveGraph> graph = _resolve(p_graph);
	ERR_FAIL_COND_V_MSG(graph.is_null() || !graph->get_handle(), 0, "WaveGraphServer.post: give a WaveGraph or the path of one.");
	ERR_FAIL_COND_V_MSG(p_node && !p_node->is_inside_tree(), 0, "WaveGraphServer.post: the node must be inside the scene tree.");
	_ensure_hooked();
	wgb::sync_mix_rate();
	const String path = graph->get_path();
	{
		const CharString p = path.utf8();
		wgapi.wg_graph_set_path(graph->get_handle(), p.get_data());
	}
	live_link::ensure_registered();
	int32_t bus_index = 0;
	BusOut *out = _bus_out(_bus_for(graph, p_bus), bus_index);
	ERR_FAIL_NULL_V(out, 0);

	ObjectRec *obj = _object_for(p_node, true);
	wg_voice *voice = wgapi.wg_voice_create(graph->get_handle());
	ERR_FAIL_NULL_V(voice, 0);
	Emission em;
	em.handle = next_handle++;
	em.object = obj ? obj->id : 0;
	em.bus = bus_index;
	em.voice = voice;
	em.graph = graph;
	em.path = path;
	// Object parameters first, then this post's own. A capture records them
	// with the post (below), not as separate writes.
	g_recording_post = true;
	if (obj) {
		const Array keys = obj->params.keys();
		for (int64_t i = 0; i < keys.size(); i++) {
			_apply_param(em, keys[i], obj->params[keys[i]]);
		}
	}
	const Array keys = p_params.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		_apply_param(em, keys[i], p_params[keys[i]]);
	}
	g_recording_post = false;
	if (obj) {
		_read_object(*obj, p_node, 0.0f);
	}
	_read_listeners(false);
	wg_emitter e = {};
	_fill_emitter(obj, e);
	const wg_listener *l = obj && obj->kind == KIND_2D ? &listener_2d : &listener_3d;
	const int32_t slot = wgapi.wg_voice_mixer_add(out->mixer, voice, l, &e);
	if (slot < 0) {
		wgapi.wg_voice_destroy(voice);
		if (slot == -2) {
			refused++;
			return 0; // the category refused it (refuse_new at its limit)
		}
		ERR_FAIL_V_MSG(0, "WaveGraphServer.post: too many voices on bus " + out->bus + ".");
	}
	em.slot = slot;
	em.trace_id = wgapi.wg_voice_trace_id(voice);
	out->slot_handles[size_t(slot)] = em.handle;
	if (obj) {
		obj->handles.push_back(em.handle);
		trace_owner[{ path, em.trace_id }] = obj->label;
	}
	posted++;
	if (live_link::tracking()) {
		_record_post(em, obj, p_params);
	}
	const int64_t h = em.handle;
	emissions.emplace(h, std::move(em));
	return h;
}

void WaveGraphServer::_stop_emission(Emission &r_em, double p_fade) {
	if (r_em.stopping || r_em.slot < 0 || r_em.bus < 0 || size_t(r_em.bus) >= buses.size()) {
		return;
	}
	r_em.stopping = true;
	if (live_link::tracking()) {
		Dictionary f;
		f["graph"] = r_em.path;
		f["voice"] = r_em.handle;
		f["value"] = p_fade;
		live_link::record_event("stop", f);
	}
	wgapi.wg_voice_mixer_stop(buses[size_t(r_em.bus)]->mixer, r_em.slot, p_fade);
}

void WaveGraphServer::stop(int64_t p_handle, double p_fade) {
	auto it = emissions.find(p_handle);
	if (it != emissions.end()) {
		_stop_emission(it->second, p_fade);
	}
}

void WaveGraphServer::stop_all(Node *p_node, double p_fade) {
	ObjectRec *obj = _object_for(p_node, false);
	if (!obj) {
		return;
	}
	for (int64_t h : obj->handles) {
		stop(h, p_fade);
	}
}

void WaveGraphServer::stop_everything(double p_fade) {
	for (auto &it : emissions) {
		_stop_emission(it.second, p_fade);
	}
}

bool WaveGraphServer::set_parameter(const Variant &p_target, const String &p_name, const Variant &p_value) {
	if (p_target.get_type() == Variant::INT) {
		auto it = emissions.find(int64_t(p_target));
		if (it == emissions.end()) {
			return false;
		}
		_apply_param(it->second, p_name, p_value);
		return true;
	}
	Node *node = Object::cast_to<Node>(p_target);
	ERR_FAIL_NULL_V_MSG(node, false, "WaveGraphServer.set_parameter: give a handle or a node.");
	ERR_FAIL_COND_V_MSG(!node->is_inside_tree(), false, "WaveGraphServer.set_parameter: the node must be inside the scene tree.");
	ObjectRec *obj = _object_for(node, true);
	// _wg_occlusion and _wg_room are emitter values the server passes every frame.
	if (p_name == String("_wg_occlusion")) {
		obj->settings.occlusion = float(double(p_value));
		return true;
	}
	if (p_name == String("_wg_room")) {
		obj->settings.room = int32_t(p_value);
		return true;
	}
	obj->params[p_name] = p_value;
	for (int64_t h : obj->handles) {
		auto it = emissions.find(h);
		if (it != emissions.end()) {
			_apply_param(it->second, p_name, p_value);
		}
	}
	return true;
}

Variant WaveGraphServer::get_parameter(const Variant &p_target, const String &p_name) const {
	if (p_target.get_type() == Variant::INT) {
		auto it = emissions.find(int64_t(p_target));
		if (it == emissions.end() || !it->second.voice) {
			return Variant();
		}
		const CharString name = p_name.utf8();
		const int32_t i = wgapi.wg_voice_find_input(it->second.voice, name.get_data());
		return i < 0 ? Variant() : Variant(double(float(wgapi.wg_voice_get_input(it->second.voice, i))));
	}
	Node *node = Object::cast_to<Node>(p_target);
	if (!node) {
		return Variant();
	}
	auto it = objects.find(node->get_instance_id());
	return it == objects.end() ? Variant() : it->second.params.get(p_name, Variant());
}

bool WaveGraphServer::fire(const Variant &p_target, const String &p_trigger) {
	std::vector<int64_t> handles;
	if (p_target.get_type() == Variant::INT) {
		handles.push_back(int64_t(p_target));
	} else if (Node *node = Object::cast_to<Node>(p_target)) {
		auto it = objects.find(node->get_instance_id());
		if (it != objects.end()) {
			handles = it->second.handles;
		}
	}
	const CharString name = p_trigger.utf8();
	bool any = false;
	for (int64_t h : handles) {
		auto it = emissions.find(h);
		if (it == emissions.end() || !it->second.voice || it->second.stopping) {
			continue;
		}
		const int32_t i = wgapi.wg_voice_find_input(it->second.voice, name.get_data());
		if (i < 0 || wgapi.wg_voice_input_type(it->second.voice, i) != WG_INPUT_TRIGGER) {
			continue;
		}
		if (live_flag::rolling()) {
			live_flag::posted_input(h, p_trigger, true, true);
		}
		if (live_link::recording()) {
			Dictionary f;
			f["graph"] = it->second.path;
			f["voice"] = it->second.handle;
			f["input"] = p_trigger;
			f["value"] = true;
			live_link::record_event("fire", f);
		}
		wgapi.wg_voice_fire(it->second.voice, i);
		any = true;
	}
	return any;
}

bool WaveGraphServer::is_playing(int64_t p_handle) const {
	auto it = emissions.find(p_handle);
	return it != emissions.end() && !it->second.stopping;
}

Array WaveGraphServer::get_nodes() const {
	Array out;
	for (const auto &it : objects) {
		if (it.second.handles.empty()) {
			continue;
		}
		if (Object *o = ObjectDB::get_instance(ObjectID(it.first))) {
			out.push_back(o);
		}
	}
	return out;
}

int32_t WaveGraphServer::set_voice_threads(int32_t p_threads) {
	voice_threads = p_threads;
	voice_threads_set = true;
	int32_t used = 1;
	for (const std::unique_ptr<BusOut> &b : buses) {
		used = wgapi.wg_voice_mixer_set_threads(b->mixer, voice_threads);
	}
	return buses.empty() ? std::max(1, p_threads) : used;
}

void WaveGraphServer::set_occlusion_db(float p_db) {
	occlusion_db = p_db;
	for (const std::unique_ptr<BusOut> &b : buses) {
		wgapi.wg_voice_mixer_set_occlusion_db(b->mixer, occlusion_db);
	}
}

PackedInt64Array WaveGraphServer::get_handles(Node *p_node) const {
	PackedInt64Array out;
	if (!p_node) {
		return out;
	}
	auto it = objects.find(p_node->get_instance_id());
	if (it != objects.end()) {
		for (int64_t h : it->second.handles) {
			out.push_back(h);
		}
	}
	return out;
}

Node *WaveGraphServer::get_node(int64_t p_handle) const {
	auto it = emissions.find(p_handle);
	if (it == emissions.end() || !it->second.object) {
		return nullptr;
	}
	return Object::cast_to<Node>(ObjectDB::get_instance(it->second.object));
}

WaveGraphServer::Settings WaveGraphServer::_settings_from(const Settings &p_base, const Dictionary &p_settings, bool p_2d) const {
	Settings s = p_base;
	// 2D distances are given in pixels, like AudioStreamPlayer2D's.
	const float scale = p_2d ? 1.0f / std::max(pixels_per_meter, 1e-3f) : 1.0f;
	if (p_settings.has("volume_db")) {
		s.volume = float(std::pow(10.0, double(p_settings["volume_db"]) / 20.0));
	}
	if (p_settings.has("attenuation")) {
		const Variant a = p_settings["attenuation"];
		if (a.get_type() == Variant::INT) {
			s.attenuation = std::clamp(int32_t(a), 0, 4);
		} else {
			const String n = a;
			s.attenuation = n == String("none") ? WG_ATTENUATION_NONE : n == String("inverse_square") ? WG_ATTENUATION_INVERSE_SQUARE
					: n == String("logarithmic") ? WG_ATTENUATION_LOGARITHMIC
					: n == String("linear") ? WG_ATTENUATION_LINEAR
											: WG_ATTENUATION_INVERSE;
		}
	}
	if (p_settings.has("unit_size")) {
		s.unit_size = float(double(p_settings["unit_size"])) * scale;
	}
	if (p_settings.has("max_distance")) {
		s.max_distance = float(double(p_settings["max_distance"])) * scale;
	}
	if (p_settings.has("exponent")) {
		s.exponent = float(double(p_settings["exponent"]));
	}
	if (p_settings.has("max_db")) {
		s.max_gain = float(std::pow(10.0, double(p_settings["max_db"]) / 20.0));
	}
	if (p_settings.has("panning")) {
		s.panning = float(double(p_settings["panning"]));
	}
	return s;
}

void WaveGraphServer::configure(Node *p_node, const Dictionary &p_settings) {
	ERR_FAIL_NULL(p_node);
	ERR_FAIL_COND_MSG(!p_node->is_inside_tree(), "WaveGraphServer.configure: the node must be inside the scene tree.");
	ObjectRec *obj = _object_for(p_node, true);
	obj->settings = _settings_from(obj->settings, p_settings, obj->kind == KIND_2D);
}

void WaveGraphServer::set_defaults(bool p_2d, const Dictionary &p_settings) {
	if (p_2d && p_settings.has("pixels_per_meter")) {
		const float ppm = std::max(1e-3f, float(double(p_settings["pixels_per_meter"])));
		defaults_2d.max_distance *= pixels_per_meter / ppm; // the same distance in pixels
		defaults_2d.unit_size *= pixels_per_meter / ppm;
		pixels_per_meter = ppm;
	}
	Settings &s = p_2d ? defaults_2d : defaults_3d;
	s = _settings_from(s, p_settings, p_2d);
}

void WaveGraphServer::set_listener(Node *p_node) {
	listener_override = p_node ? p_node->get_instance_id() : 0;
	listener_frame = UINT64_MAX;
}

Node *WaveGraphServer::get_listener() const {
	return Object::cast_to<Node>(ObjectDB::get_instance(listener_override));
}

void WaveGraphServer::set_category_bus(const String &p_category, const String &p_bus) {
	if (p_bus.is_empty()) {
		category_buses.erase(p_category);
	} else {
		category_buses[p_category] = p_bus;
	}
}

void WaveGraphServer::_forget(int64_t p_handle) {
	auto it = emissions.find(p_handle);
	if (it == emissions.end()) {
		return;
	}
	Emission &em = it->second;
	if (em.object) {
		auto o = objects.find(em.object);
		if (o != objects.end()) {
			std::vector<int64_t> &hs = o->second.handles;
			hs.erase(std::remove(hs.begin(), hs.end(), p_handle), hs.end());
		}
	}
	if (live_flag::rolling()) {
		live_flag::posted_ended(p_handle);
	}
	const std::pair<String, int64_t> key(em.path, em.trace_id);
	if (trace_owner.count(key)) {
		trace_ended.push_back(key);
		while (trace_ended.size() > TRACE_HISTORY) {
			trace_owner.erase(trace_ended.front());
			trace_ended.pop_front();
		}
	}
	emissions.erase(it);
	finished_count++;
}

void WaveGraphServer::_collect() {
	collected.resize(256);
	for (std::unique_ptr<BusOut> &b : buses) {
		for (;;) {
			const int32_t n = wgapi.wg_voice_mixer_collect(b->mixer, collected.data(), int32_t(collected.size()));
			for (int32_t i = 0; i < n; i++) {
				const int32_t slot = collected[size_t(i)];
				const int64_t h = b->slot_handles[size_t(slot)];
				b->slot_handles[size_t(slot)] = 0;
				if (h) {
					auto it = emissions.find(h);
					if (it != emissions.end()) {
						it->second.voice = nullptr; // destroyed by the mixer
					}
					_forget(h);
					emit_signal("finished", h);
				}
			}
			if (n < int32_t(collected.size())) {
				break;
			}
		}
	}
}

void WaveGraphServer::update(double p_delta) {
	const uint64_t t0 = Time::get_singleton()->get_ticks_usec();
	_collect();
	if (emissions.empty()) {
		update_usec_last = Time::get_singleton()->get_ticks_usec() - t0;
		return;
	}
	_read_listeners(true);
	if (live_link::tracking()) {
		_record_listener();
	}
	for (std::unique_ptr<BusOut> &b : buses) {
		b->batch.clear();
		b->batch_2d.clear();
	}
	const float delta = float(p_delta);
	for (auto &it : objects) {
		ObjectRec &obj = it.second;
		if (obj.handles.empty()) {
			continue;
		}
		if (obj.kind != KIND_NONE) {
			Node *node = Object::cast_to<Node>(ObjectDB::get_instance(obj.id));
			if (!node) {
				continue;
			}
			_read_object(obj, node, delta);
			if (live_link::tracking() && live_link::record_moved(obj.id, obj.position)) {
				_record_transform(obj);
			}
		}
		wg_emitter em = {};
		_fill_emitter(&obj, em);
		for (int64_t h : obj.handles) {
			auto e = emissions.find(h);
			if (e == emissions.end() || e->second.slot < 0) {
				continue;
			}
			BusOut &b = *buses[size_t(e->second.bus)];
			em.slot = e->second.slot;
			(obj.kind == KIND_2D ? b.batch_2d : b.batch).push_back(em);
		}
	}
	for (std::unique_ptr<BusOut> &b : buses) {
		// 2D and 3D objects measure against their own listener.
		if (!b->batch.empty()) {
			wgapi.wg_voice_mixer_update(b->mixer, &listener_3d, b->batch.data(), int32_t(b->batch.size()));
		}
		if (!b->batch_2d.empty()) {
			wgapi.wg_voice_mixer_update(b->mixer, &listener_2d, b->batch_2d.data(), int32_t(b->batch_2d.size()));
		}
	}
	update_usec_last = Time::get_singleton()->get_ticks_usec() - t0;
	update_usec_total += update_usec_last;
	updates++;
}

PackedVector2Array WaveGraphServer::mix(int32_t p_frames, const String &p_bus) {
	PackedVector2Array out;
	ERR_FAIL_COND_V_MSG(output_enabled, out, "WaveGraphServer.mix: turn the output off first (set_output_enabled(false)); the bus players mix otherwise.");
	ERR_FAIL_COND_V(p_frames <= 0, out);
	out.resize(p_frames);
	BusOut *b = nullptr;
	for (std::unique_ptr<BusOut> &x : buses) {
		if (x->bus == (p_bus.is_empty() ? String("Master") : p_bus)) {
			b = x.get();
		}
	}
	float *data = reinterpret_cast<float *>(out.ptrw());
	if (!b) {
		std::fill_n(data, size_t(p_frames) * 2, 0.0f);
		return out;
	}
	wgb::AuditScope audit;
	wgapi.wg_voice_mixer_mix(b->mixer, data, p_frames, 1.0f);
	return out;
}

Vector2 WaveGraphServer::get_gains(int64_t p_handle) const {
	auto it = emissions.find(p_handle);
	if (it == emissions.end() || it->second.slot < 0) {
		return Vector2();
	}
	float l = 0.0f, r = 0.0f;
	wgapi.wg_voice_mixer_gains(buses[size_t(it->second.bus)]->mixer, it->second.slot, &l, &r);
	return Vector2(l, r);
}

int32_t WaveGraphServer::get_object_count() const {
	int32_t n = 0;
	for (const auto &it : objects) {
		n += it.second.handles.empty() ? 0 : 1;
	}
	return n;
}

Dictionary WaveGraphServer::get_stats() const {
	Dictionary d;
	d["voices"] = int64_t(emissions.size());
	d["objects"] = get_object_count();
	d["posted"] = int64_t(posted);
	d["refused"] = int64_t(refused);
	d["finished"] = int64_t(finished_count);
	d["update_usec"] = int64_t(update_usec_last);
	d["update_usec_average"] = updates ? double(update_usec_total) / double(updates) : 0.0;
	d["updates"] = int64_t(updates);
	uint64_t calls = 0, frames = 0, ns = 0, ns_max = 0, ns_update = 0, parallel = 0;
	int32_t mixed = 0;
	int32_t lite = 0;
	Dictionary per_bus;
	for (const std::unique_ptr<BusOut> &b : buses) {
		wg_voice_mixer_stats s = {};
		s.struct_size = sizeof(s);
		wgapi.wg_voice_mixer_stats_get(b->mixer, &s);
		calls += s.calls;
		frames += s.frames;
		ns += s.ns_total;
		ns_max = std::max(ns_max, s.ns_max);
		ns_update += s.ns_update;
		mixed += s.voices_mixed;
		lite += wgapi.wg_voice_mixer_lite_count(b->mixer);
		Dictionary bd;
		bd["voices"] = s.voices;
		bd["calls"] = int64_t(s.calls);
		bd["mix_usec_per_call"] = s.calls ? double(s.ns_total) / double(s.calls) / 1000.0 : 0.0;
		bd["threads"] = s.threads;
		bd["parallel_calls"] = int64_t(s.parallel_calls);
		parallel += s.parallel_calls;
		per_bus[b->bus] = bd;
	}
	d["buses"] = per_bus;
	d["mix_calls"] = int64_t(calls);
	d["mix_frames"] = int64_t(frames);
	d["mix_seconds_total"] = double(ns) * 1e-9;
	d["mix_usec_per_call"] = calls ? double(ns) / double(calls) / 1000.0 : 0.0;
	d["mix_usec_max"] = double(ns_max) / 1000.0;
	d["voices_mixed"] = mixed;
	d["voice_threads"] = voice_threads; // set_voice_threads (docs: runtime.md "CPU and threads")
	d["parallel_calls"] = int64_t(parallel);
	d["lite_voices"] = lite; // on the lite path (docs/performance.md "Many voices")
	d["runtime_update_usec_total"] = double(ns_update) / 1000.0;
	return d;
}

void WaveGraphServer::reset_stats() {
	update_usec_last = update_usec_total = updates = 0;
	posted = refused = finished_count = 0;
	// The mixers' own counters keep running; get_stats() deltas are the caller's.
}

Array WaveGraphServer::get_emitters(int32_t p_max) const {
	Array out;
	for (const auto &it : objects) {
		const ObjectRec &o = it.second;
		if (o.handles.empty()) {
			continue;
		}
		if (p_max >= 0 && out.size() >= p_max) {
			break;
		}
		Dictionary d;
		d["object"] = o.label;
		d["kind"] = o.kind == KIND_3D ? "3d" : o.kind == KIND_2D ? "2d"
																 : "none";
		Array pos;
		pos.push_back(o.position.x);
		pos.push_back(o.position.y);
		pos.push_back(o.position.z);
		d["position"] = pos;
		Array sounds;
		for (int64_t h : o.handles) {
			auto e = emissions.find(h);
			if (e == emissions.end()) {
				continue;
			}
			Dictionary s;
			s["handle"] = h;
			s["graph"] = e->second.path;
			s["voice"] = e->second.trace_id;
			s["bus"] = buses[size_t(e->second.bus)]->bus;
			s["stopping"] = e->second.stopping;
			if (e->second.voice) {
				s["virtual"] = wgapi.wg_voice_is_virtual(e->second.voice) != 0;
				s["distance"] = wgapi.wg_voice_get_listener_distance(e->second.voice);
			}
			sounds.push_back(s);
		}
		d["sounds"] = sounds;
		d["parameters"] = o.params;
		out.push_back(d);
	}
	return out;
}

bool WaveGraphServer::get_sound_info(int64_t p_handle, SoundInfo &r_info) const {
	auto e = emissions.find(p_handle);
	if (e == emissions.end()) {
		return false;
	}
	auto o = objects.find(e->second.object);
	if (o != objects.end()) {
		r_info.object = o->second.label;
		r_info.kind = o->second.kind == KIND_3D ? "3d" : (o->second.kind == KIND_2D ? "2d" : "none");
	}
	r_info.bus = buses[size_t(e->second.bus)]->bus;
	if (e->second.voice) {
		r_info.distance = wgapi.wg_voice_get_listener_distance(e->second.voice);
	}
	const Vector2 g = get_gains(p_handle);
	r_info.gain = std::max(double(g.x), double(g.y));
	return true;
}

String WaveGraphServer::owner_of(const String &p_graph_path, int64_t p_trace_id) const {
	auto it = trace_owner.find({ p_graph_path, p_trace_id });
	return it == trace_owner.end() ? String() : it->second;
}

// --- GDScript surface: static calls on the class (WaveGraphServer.post(...)) ---

namespace {

WaveGraphServer *srv() {
	WaveGraphServer *s = WaveGraphServer::get_singleton();
	ERR_FAIL_NULL_V_MSG(s, nullptr, "WaveGraphServer isn't available (the runtime didn't load).");
	return s;
}

int64_t s_post(const Variant &p_graph, Node *p_node, const Dictionary &p_params, const String &p_bus) {
	WaveGraphServer *s = srv();
	return s ? s->post(p_graph, p_node, p_params, p_bus) : 0;
}
void s_stop(int64_t p_handle, double p_fade) {
	if (WaveGraphServer *s = srv()) {
		s->stop(p_handle, p_fade);
	}
}
void s_stop_all(Node *p_node, double p_fade) {
	if (WaveGraphServer *s = srv()) {
		s->stop_all(p_node, p_fade);
	}
}
void s_stop_everything(double p_fade) {
	if (WaveGraphServer *s = srv()) {
		s->stop_everything(p_fade);
	}
}
bool s_set_parameter(const Variant &p_target, const String &p_name, const Variant &p_value) {
	WaveGraphServer *s = srv();
	return s && s->set_parameter(p_target, p_name, p_value);
}
Variant s_get_parameter(const Variant &p_target, const String &p_name) {
	WaveGraphServer *s = srv();
	return s ? s->get_parameter(p_target, p_name) : Variant();
}
bool s_fire(const Variant &p_target, const String &p_trigger) {
	WaveGraphServer *s = srv();
	return s && s->fire(p_target, p_trigger);
}
bool s_is_playing(int64_t p_handle) {
	WaveGraphServer *s = srv();
	return s && s->is_playing(p_handle);
}
PackedInt64Array s_get_handles(Node *p_node) {
	WaveGraphServer *s = srv();
	return s ? s->get_handles(p_node) : PackedInt64Array();
}
Node *s_get_node(int64_t p_handle) {
	WaveGraphServer *s = srv();
	return s ? s->get_node(p_handle) : nullptr;
}
void s_configure(Node *p_node, const Dictionary &p_settings) {
	if (WaveGraphServer *s = srv()) {
		s->configure(p_node, p_settings);
	}
}
void s_set_defaults(bool p_2d, const Dictionary &p_settings) {
	if (WaveGraphServer *s = srv()) {
		s->set_defaults(p_2d, p_settings);
	}
}
void s_set_listener(Node *p_node) {
	if (WaveGraphServer *s = srv()) {
		s->set_listener(p_node);
	}
}
void s_set_category_bus(const String &p_category, const String &p_bus) {
	if (WaveGraphServer *s = srv()) {
		s->set_category_bus(p_category, p_bus);
	}
}
void s_set_default_bus(const String &p_bus) {
	if (WaveGraphServer *s = srv()) {
		s->set_default_bus(p_bus);
	}
}
void s_set_output_enabled(bool p_enabled) {
	if (WaveGraphServer *s = srv()) {
		s->set_output_enabled(p_enabled);
	}
}
void s_set_auto_update(bool p_enabled) {
	if (WaveGraphServer *s = srv()) {
		s->set_auto_update(p_enabled);
	}
}
void s_update(double p_delta) {
	if (WaveGraphServer *s = srv()) {
		s->update(p_delta);
	}
}
PackedVector2Array s_mix(int32_t p_frames, const String &p_bus) {
	WaveGraphServer *s = srv();
	return s ? s->mix(p_frames, p_bus) : PackedVector2Array();
}
Vector2 s_get_gains(int64_t p_handle) {
	WaveGraphServer *s = srv();
	return s ? s->get_gains(p_handle) : Vector2();
}
int32_t s_get_voice_count() {
	WaveGraphServer *s = srv();
	return s ? s->get_voice_count() : 0;
}
int32_t s_get_object_count() {
	WaveGraphServer *s = srv();
	return s ? s->get_object_count() : 0;
}
Dictionary s_get_stats() {
	WaveGraphServer *s = srv();
	return s ? s->get_stats() : Dictionary();
}
void s_reset_stats() {
	if (WaveGraphServer *s = srv()) {
		s->reset_stats();
	}
}
Array s_get_emitters(int32_t p_max) {
	WaveGraphServer *s = srv();
	return s ? s->get_emitters(p_max) : Array();
}
Node *s_get_listener() {
	WaveGraphServer *s = srv();
	return s ? s->get_listener() : nullptr;
}
Array s_get_nodes() {
	WaveGraphServer *s = srv();
	return s ? s->get_nodes() : Array();
}
int64_t s_set_voice_threads(int64_t p_threads) {
	WaveGraphServer *s = srv();
	return s ? s->set_voice_threads(int32_t(p_threads)) : 0;
}
int64_t s_get_voice_threads() {
	WaveGraphServer *s = srv();
	return s ? s->get_voice_threads() : 1;
}
void s_set_occlusion_db(float p_db) {
	if (WaveGraphServer *s = srv()) {
		s->set_occlusion_db(p_db);
	}
}

} // namespace

void WaveGraphServer::_bind_methods() {
	const char *c = "WaveGraphServer";
	ClassDB::bind_static_method(c, D_METHOD("get_singleton"), &WaveGraphServer::get_singleton_object);
	ClassDB::bind_static_method(c, D_METHOD("post", "graph", "node", "params", "bus"), &s_post, DEFVAL(Dictionary()), DEFVAL(String()));
	ClassDB::bind_static_method(c, D_METHOD("stop", "handle", "fade"), &s_stop, DEFVAL(0.0));
	ClassDB::bind_static_method(c, D_METHOD("stop_all", "node", "fade"), &s_stop_all, DEFVAL(0.0));
	ClassDB::bind_static_method(c, D_METHOD("stop_everything", "fade"), &s_stop_everything, DEFVAL(0.0));
	ClassDB::bind_static_method(c, D_METHOD("set_parameter", "target", "name", "value"), &s_set_parameter);
	ClassDB::bind_static_method(c, D_METHOD("get_parameter", "target", "name"), &s_get_parameter);
	ClassDB::bind_static_method(c, D_METHOD("fire", "target", "trigger"), &s_fire);
	ClassDB::bind_static_method(c, D_METHOD("is_playing", "handle"), &s_is_playing);
	ClassDB::bind_static_method(c, D_METHOD("get_handles", "node"), &s_get_handles);
	ClassDB::bind_static_method(c, D_METHOD("get_node", "handle"), &s_get_node);
	ClassDB::bind_static_method(c, D_METHOD("configure", "node", "settings"), &s_configure);
	ClassDB::bind_static_method(c, D_METHOD("set_defaults", "for_2d", "settings"), &s_set_defaults);
	ClassDB::bind_static_method(c, D_METHOD("set_listener", "node"), &s_set_listener);
	ClassDB::bind_static_method(c, D_METHOD("set_category_bus", "category", "bus"), &s_set_category_bus);
	ClassDB::bind_static_method(c, D_METHOD("set_default_bus", "bus"), &s_set_default_bus);
	ClassDB::bind_static_method(c, D_METHOD("set_output_enabled", "enabled"), &s_set_output_enabled);
	ClassDB::bind_static_method(c, D_METHOD("set_auto_update", "enabled"), &s_set_auto_update);
	ClassDB::bind_static_method(c, D_METHOD("update", "delta"), &s_update);
	ClassDB::bind_static_method(c, D_METHOD("mix", "frames", "bus"), &s_mix, DEFVAL(String("Master")));
	ClassDB::bind_static_method(c, D_METHOD("get_gains", "handle"), &s_get_gains);
	ClassDB::bind_static_method(c, D_METHOD("get_voice_count"), &s_get_voice_count);
	ClassDB::bind_static_method(c, D_METHOD("get_object_count"), &s_get_object_count);
	ClassDB::bind_static_method(c, D_METHOD("get_stats"), &s_get_stats);
	ClassDB::bind_static_method(c, D_METHOD("reset_stats"), &s_reset_stats);
	ClassDB::bind_static_method(c, D_METHOD("get_emitters", "max"), &s_get_emitters, DEFVAL(-1));
	ClassDB::bind_static_method(c, D_METHOD("get_nodes"), &s_get_nodes);
	ClassDB::bind_static_method(c, D_METHOD("get_listener"), &s_get_listener);
	ClassDB::bind_static_method(c, D_METHOD("set_occlusion_db", "db"), &s_set_occlusion_db);
	ClassDB::bind_static_method(c, D_METHOD("set_voice_threads", "threads"), &s_set_voice_threads);
	ClassDB::bind_static_method(c, D_METHOD("get_voice_threads"), &s_get_voice_threads);
	ADD_SIGNAL(MethodInfo("finished", PropertyInfo(Variant::INT, "handle")));
}
