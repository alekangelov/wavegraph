// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — the WaveGraphSpatial singleton (see
// wave_graph_spatial.h).

#include "wave_graph_spatial.h"

#include "wave_graph_surround.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include <algorithm>
#include <vector>

using namespace godot;

WaveGraphSpatial *WaveGraphSpatial::singleton = nullptr;

namespace {

void put3(float r_out[3], const Vector3 &p_v) {
	r_out[0] = float(p_v.x);
	r_out[1] = float(p_v.y);
	r_out[2] = float(p_v.z);
}

wg_pan to_pan(const Dictionary &p_pan) {
	wg_pan p = {};
	p.struct_size = sizeof(wg_pan);
	p.mode = int32_t(p_pan.get("mode", WG_PAN_BED));
	p.azimuth = float(double(p_pan.get("azimuth", 0.0)));
	p.elevation = float(double(p_pan.get("elevation", 0.0)));
	p.width = float(double(p_pan.get("width", 0.0)));
	p.spread = float(double(p_pan.get("spread", 0.0)));
	p.lfe = float(double(p_pan.get("lfe", 0.0)));
	return p;
}

} // namespace

void WaveGraphSpatial::create_singleton() {
	if (!singleton) {
		singleton = memnew(WaveGraphSpatial);
		Engine::get_singleton()->register_singleton("WaveGraphSpatial", singleton);
	}
}

void WaveGraphSpatial::free_singleton() {
	if (singleton) {
		Engine::get_singleton()->unregister_singleton("WaveGraphSpatial");
		memdelete(singleton);
		singleton = nullptr;
	}
}

void WaveGraphSpatial::_bind_methods() {
	ClassDB::bind_method(D_METHOD("layout_channels", "layout"), &WaveGraphSpatial::layout_channels);
	ClassDB::bind_method(D_METHOD("speaker_names", "layout"), &WaveGraphSpatial::speaker_names);
	ClassDB::bind_method(D_METHOD("speakers", "layout"), &WaveGraphSpatial::speakers);
	ClassDB::bind_method(D_METHOD("pan_gains", "layout", "azimuth", "elevation", "spread"), &WaveGraphSpatial::pan_gains, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("downmix_matrix", "from_layout", "to_layout"), &WaveGraphSpatial::downmix_matrix);
	ClassDB::bind_method(D_METHOD("downmix", "from_layout", "to_layout", "frames"), &WaveGraphSpatial::downmix);
	ClassDB::bind_method(D_METHOD("get_output_layout"), &WaveGraphSpatial::get_output_layout);
	ClassDB::bind_method(D_METHOD("render_multichannel", "graph", "layout", "pan", "frames", "inputs", "legacy"), &WaveGraphSpatial::render_multichannel, DEFVAL(Dictionary()), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("diffraction_model", "bend_degrees"), &WaveGraphSpatial::diffraction_model);
	ClassDB::bind_method(D_METHOD("solve_propagation", "portals", "source_room", "source", "listener_room", "listener", "max_portals"), &WaveGraphSpatial::solve_propagation, DEFVAL(4));
	ClassDB::bind_method(D_METHOD("image_source", "room", "source", "listener", "speed_of_sound"), &WaveGraphSpatial::image_source, DEFVAL(343.0));
	ClassDB::bind_method(D_METHOD("reflections_acquire"), &WaveGraphSpatial::reflections_acquire);
	ClassDB::bind_method(D_METHOD("reflections_release", "slot"), &WaveGraphSpatial::reflections_release);
	ClassDB::bind_method(D_METHOD("reflections_set", "slot", "taps"), &WaveGraphSpatial::reflections_set);
	ClassDB::bind_method(D_METHOD("set_live_snapshot", "snapshot"), &WaveGraphSpatial::set_live_snapshot);
	ClassDB::bind_method(D_METHOD("get_live_snapshot"), &WaveGraphSpatial::get_live_snapshot);
	ClassDB::bind_method(D_METHOD("is_live_watched"), &WaveGraphSpatial::is_live_watched);
	ClassDB::bind_method(D_METHOD("take_live_snapshot"), &WaveGraphSpatial::take_live_snapshot);

	BIND_ENUM_CONSTANT(LAYOUT_STEREO);
	BIND_ENUM_CONSTANT(LAYOUT_5_1);
	BIND_ENUM_CONSTANT(LAYOUT_7_1);
	BIND_ENUM_CONSTANT(LAYOUT_7_1_4);
}

int32_t WaveGraphSpatial::layout_channels(int32_t p_layout) const {
	return wgapi.wg_layout_channels(p_layout);
}

PackedStringArray WaveGraphSpatial::speaker_names(int32_t p_layout) const {
	PackedStringArray out;
	const int32_t n = wgapi.wg_layout_channels(p_layout);
	for (int32_t c = 0; c < n; c++) {
		wg_speaker s = {};
		wgapi.wg_layout_speaker(p_layout, c, &s);
		out.push_back(String(s.name));
	}
	return out;
}

Array WaveGraphSpatial::speakers(int32_t p_layout) const {
	Array out;
	const int32_t n = wgapi.wg_layout_channels(p_layout);
	for (int32_t c = 0; c < n; c++) {
		wg_speaker s = {};
		wgapi.wg_layout_speaker(p_layout, c, &s);
		Dictionary d;
		d["name"] = String(s.name);
		d["azimuth"] = s.azimuth;
		d["elevation"] = s.elevation;
		d["lfe"] = s.lfe != 0;
		out.push_back(d);
	}
	return out;
}

PackedFloat32Array WaveGraphSpatial::pan_gains(int32_t p_layout, float p_azimuth, float p_elevation, float p_spread) const {
	PackedFloat32Array out;
	float g[WG_MAX_CHANNELS];
	const int32_t n = wgapi.wg_pan_gains(p_layout, p_azimuth, p_elevation, p_spread, g, WG_MAX_CHANNELS);
	out.resize(n);
	for (int32_t c = 0; c < n; c++) {
		out[c] = g[c];
	}
	return out;
}

PackedFloat32Array WaveGraphSpatial::downmix_matrix(int32_t p_from, int32_t p_to) const {
	PackedFloat32Array out;
	float m[WG_MAX_CHANNELS * WG_MAX_CHANNELS];
	const int32_t n = wgapi.wg_downmix_matrix(p_from, p_to, m, WG_MAX_CHANNELS * WG_MAX_CHANNELS);
	out.resize(n);
	for (int32_t i = 0; i < n; i++) {
		out[i] = m[i];
	}
	return out;
}

PackedFloat32Array WaveGraphSpatial::downmix(int32_t p_from, int32_t p_to, const PackedFloat32Array &p_frames) const {
	PackedFloat32Array out;
	const int32_t nf = wgapi.wg_layout_channels(p_from);
	const int32_t nt = wgapi.wg_layout_channels(p_to);
	if (nf == 0 || nt == 0) {
		return out;
	}
	const int32_t frames = int32_t(p_frames.size() / nf);
	out.resize(int64_t(frames) * nt);
	wgapi.wg_downmix(p_from, p_to, p_frames.ptr(), out.ptrw(), frames);
	return out;
}

int32_t WaveGraphSpatial::get_output_layout() const {
	return WaveGraphSurround::output_layout();
}

PackedFloat32Array WaveGraphSpatial::render_multichannel(const Ref<WaveGraph> &p_graph, int32_t p_layout, const Dictionary &p_pan, int32_t p_frames, const Dictionary &p_inputs, bool p_legacy) const {
	PackedFloat32Array out;
	const int32_t n = p_legacy ? 2 : wgapi.wg_layout_channels(p_layout);
	if (p_graph.is_null() || !p_graph->get_handle() || n == 0 || p_frames <= 0) {
		return out;
	}
	wgb::sync_mix_rate();
	wg_voice *v = wgapi.wg_voice_create(p_graph->get_handle());
	const Array keys = p_inputs.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		const CharString name = String(keys[i]).utf8();
		const int32_t idx = wgapi.wg_voice_find_input(v, name.get_data());
		if (idx >= 0) {
			wgapi.wg_voice_set_input(v, idx, double(p_inputs[keys[i]]));
		}
	}
	wgapi.wg_voice_start(v);
	out.resize(int64_t(p_frames) * n);
	float *w = out.ptrw();
	const wg_pan pan = to_pan(p_pan);
	wg_pan_state st = {};
	constexpr int32_t BLOCK = 512; // like a player's callbacks
	for (int32_t done = 0; done < p_frames; done += BLOCK) {
		const int32_t want = std::min(BLOCK, p_frames - done);
		float *dst = w + int64_t(done) * n;
		if (p_legacy) {
			wgapi.wg_voice_mix(v, dst, want, 1.0f);
		} else {
			wgapi.wg_voice_mix_multi(v, dst, want, 1.0f, p_layout, &pan, &st);
		}
	}
	wgapi.wg_voice_destroy(v);
	return out;
}

Vector2 WaveGraphSpatial::diffraction_model(float p_bend_degrees) const {
	float g = 1.0f, fc = 20000.0f;
	wgapi.wg_diffraction_model(p_bend_degrees, &g, &fc);
	return Vector2(g, fc);
}

Dictionary WaveGraphSpatial::solve_propagation(const Array &p_portals, int32_t p_source_room, const Vector3 &p_source, int32_t p_listener_room, const Vector3 &p_listener, int32_t p_max_portals) const {
	std::vector<wg_portal> portals(size_t(p_portals.size()));
	for (int64_t i = 0; i < p_portals.size(); i++) {
		const Dictionary d = p_portals[i];
		wg_portal &p = portals[size_t(i)];
		put3(p.center, d.get("center", Vector3()));
		put3(p.normal, Vector3(d.get("normal", Vector3(0, 0, 1))).normalized());
		put3(p.right, Vector3(d.get("right", Vector3(1, 0, 0))).normalized());
		const Vector2 size = d.get("size", Vector2(1, 2));
		p.half_width = float(size.x) * 0.5f;
		p.half_height = float(size.y) * 0.5f;
		const Variant rooms = d.get("rooms", Vector2i());
		if (rooms.get_type() == Variant::VECTOR2I) {
			p.room_a = Vector2i(rooms).x;
			p.room_b = Vector2i(rooms).y;
		} else if (rooms.get_type() == Variant::ARRAY && Array(rooms).size() >= 2) {
			p.room_a = int32_t(Array(rooms)[0]);
			p.room_b = int32_t(Array(rooms)[1]);
		}
		p.open = float(double(d.get("open", 1.0)));
	}
	float src[3], lis[3];
	put3(src, p_source);
	put3(lis, p_listener);
	wg_propagation_path path = {};
	wgapi.wg_propagation_solve(portals.data(), int32_t(portals.size()), p_source_room, src, p_listener_room, lis, p_max_portals, &path);
	Dictionary r;
	r["found"] = path.found != 0;
	PackedInt32Array ids;
	Array points;
	for (int32_t i = 0; i < path.portal_count; i++) {
		ids.push_back(path.portals[i]);
		points.push_back(Vector3(path.points[i][0], path.points[i][1], path.points[i][2]));
	}
	r["portals"] = ids;
	r["points"] = points;
	r["distance"] = path.distance;
	r["direct_distance"] = path.direct_distance;
	r["bend_degrees"] = path.bend_degrees;
	r["diffraction"] = path.diffraction;
	r["gain"] = path.gain;
	r["cutoff_hz"] = path.cutoff_hz;
	r["virtual_position"] = Vector3(path.virtual_position[0], path.virtual_position[1], path.virtual_position[2]);
	return r;
}

PackedFloat32Array WaveGraphSpatial::image_source(const Dictionary &p_room, const Vector3 &p_source, const Transform3D &p_listener, float p_speed_of_sound) const {
	PackedFloat32Array out;
	wg_acoustic_box box = {};
	const Transform3D t = p_room.get("transform", Transform3D());
	const Vector3 size = p_room.get("size", Vector3(1, 1, 1));
	const Vector3 scale = t.basis.get_scale();
	const Basis axes = t.basis.orthonormalized();
	put3(box.center, t.origin);
	for (int32_t a = 0; a < 3; a++) {
		put3(box.axes[a], axes.get_column(a));
	}
	box.half_extents[0] = float(size.x * scale.x) * 0.5f;
	box.half_extents[1] = float(size.y * scale.y) * 0.5f;
	box.half_extents[2] = float(size.z * scale.z) * 0.5f;
	const PackedFloat32Array abs = p_room.get("absorption", PackedFloat32Array());
	for (int32_t f = 0; f < 6; f++) {
		for (int32_t b = 0; b < 3; b++) {
			const int64_t i = int64_t(f) * 3 + b;
			box.absorption[f][b] = i < abs.size() ? abs[i] : 0.05f;
		}
	}
	float src[3], lis[3], basis[3][3];
	put3(src, p_source);
	put3(lis, p_listener.origin);
	const Basis lb = p_listener.basis.orthonormalized();
	for (int32_t a = 0; a < 3; a++) {
		put3(basis[a], lb.get_column(a));
	}
	wg_reflection_tap taps[WG_MAX_REFLECTION_TAPS];
	const int32_t n = wgapi.wg_reflections_image_source(&box, src, lis, basis, p_speed_of_sound, taps, WG_MAX_REFLECTION_TAPS);
	out.resize(int64_t(n) * 5);
	for (int32_t i = 0; i < n; i++) {
		out[i * 5 + 0] = taps[i].delay_ms;
		out[i * 5 + 1] = taps[i].gain;
		out[i * 5 + 2] = taps[i].azimuth;
		out[i * 5 + 3] = taps[i].elevation;
		out[i * 5 + 4] = taps[i].cutoff_hz;
	}
	return out;
}

int32_t WaveGraphSpatial::reflections_acquire() {
	return wgapi.wg_reflections_acquire();
}

void WaveGraphSpatial::reflections_release(int32_t p_slot) {
	wgapi.wg_reflections_release(p_slot);
}

bool WaveGraphSpatial::reflections_set(int32_t p_slot, const PackedFloat32Array &p_taps) {
	wg_reflection_tap taps[WG_MAX_REFLECTION_TAPS];
	const int32_t n = std::min<int32_t>(int32_t(p_taps.size() / 5), WG_MAX_REFLECTION_TAPS);
	for (int32_t i = 0; i < n; i++) {
		taps[i].delay_ms = p_taps[i * 5 + 0];
		taps[i].gain = p_taps[i * 5 + 1];
		taps[i].azimuth = p_taps[i * 5 + 2];
		taps[i].elevation = p_taps[i * 5 + 3];
		taps[i].cutoff_hz = p_taps[i * 5 + 4];
	}
	return wgapi.wg_reflections_set(p_slot, taps, n) == WG_OK;
}

void WaveGraphSpatial::set_live_snapshot(const Dictionary &p_snapshot) {
	live_snapshot = p_snapshot;
}

Dictionary WaveGraphSpatial::get_live_snapshot() const {
	return live_snapshot;
}

bool WaveGraphSpatial::is_live_watched() const {
	// Studio polls at about 10 Hz; two seconds without a poll ends it.
	return watched_usec != 0 && Time::get_singleton()->get_ticks_usec() - watched_usec < 2000000;
}

Dictionary WaveGraphSpatial::take_live_snapshot() {
	watched_usec = Time::get_singleton()->get_ticks_usec();
	return live_snapshot;
}
