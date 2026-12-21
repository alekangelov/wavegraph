// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — the WaveGraphSpatial singleton: speaker layouts,
// panning and downmix, portal propagation, diffraction and early
// reflections from the runtime (wg.h "Spatial"), for the GDScript scene
// logic in addons/wavegraph/runtime/ (WaveGraphAcoustics, WaveGraphRoom,
// WaveGraphPortal, WaveGraphEmitter3D) and for game code. Also holds the
// acoustics snapshot that Live Link sends to WaveGraph Studio's Rooms view.

#pragma once

#include "runtime_api.h"
#include "wave_graph.h"

#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>

namespace godot {

class WaveGraphSpatial : public Object {
	GDCLASS(WaveGraphSpatial, Object)

	static WaveGraphSpatial *singleton;
	Dictionary live_snapshot;
	uint64_t watched_usec = 0;

protected:
	static void _bind_methods();

public:
	enum Layout {
		LAYOUT_STEREO = WG_LAYOUT_STEREO,
		LAYOUT_5_1 = WG_LAYOUT_5_1,
		LAYOUT_7_1 = WG_LAYOUT_7_1,
		LAYOUT_7_1_4 = WG_LAYOUT_7_1_4,
	};

	static WaveGraphSpatial *get_singleton() { return singleton; }
	static void create_singleton();
	static void free_singleton();

	// Layouts, panning, downmix.
	int32_t layout_channels(int32_t p_layout) const;
	PackedStringArray speaker_names(int32_t p_layout) const;
	Array speakers(int32_t p_layout) const; // [{name, azimuth, elevation, lfe}]
	PackedFloat32Array pan_gains(int32_t p_layout, float p_azimuth, float p_elevation, float p_spread = 0.0f) const;
	PackedFloat32Array downmix_matrix(int32_t p_from, int32_t p_to) const;
	PackedFloat32Array downmix(int32_t p_from, int32_t p_to, const PackedFloat32Array &p_frames) const;
	int32_t get_output_layout() const;
	// One voice of the graph rendered into a layout (interleaved). pan:
	// {mode: 0 bed | 1 position, azimuth, elevation, width, spread, lfe}.
	// legacy: through wg_voice_mix instead (stereo only), for comparisons.
	PackedFloat32Array render_multichannel(const Ref<WaveGraph> &p_graph, int32_t p_layout, const Dictionary &p_pan, int32_t p_frames, const Dictionary &p_inputs = Dictionary(), bool p_legacy = false) const;

	// Propagation. portals: [{center: Vector3, normal: Vector3, right: Vector3,
	// size: Vector2 (width, height), rooms: Vector2i or [a, b], open: float}].
	Vector2 diffraction_model(float p_bend_degrees) const; // (gain, cutoff Hz)
	Dictionary solve_propagation(const Array &p_portals, int32_t p_source_room, const Vector3 &p_source, int32_t p_listener_room, const Vector3 &p_listener, int32_t p_max_portals = 4) const;

	// Early reflections. room: {transform: Transform3D (box centre and axes,
	// scale ignored), size: Vector3, absorption: PackedFloat32Array of 18
	// (6 faces x low, mid, high)}. Taps: PackedFloat32Array of 5 per tap
	// (delay_ms, gain, azimuth, elevation, cutoff_hz).
	PackedFloat32Array image_source(const Dictionary &p_room, const Vector3 &p_source, const Transform3D &p_listener, float p_speed_of_sound = 343.0f) const;
	int32_t reflections_acquire();
	void reflections_release(int32_t p_slot);
	bool reflections_set(int32_t p_slot, const PackedFloat32Array &p_taps);

	// Live Link: WaveGraphAcoustics publishes a snapshot while Studio watches.
	void set_live_snapshot(const Dictionary &p_snapshot);
	Dictionary get_live_snapshot() const;
	bool is_live_watched() const;
	Dictionary take_live_snapshot(); // live_server: marks the snapshot watched
};

} // namespace godot

VARIANT_ENUM_CAST(WaveGraphSpatial::Layout);
