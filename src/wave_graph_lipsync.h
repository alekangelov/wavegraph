// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — WaveGraphLipSync: drives a mouth from a playing
// WaveGraph voice's lip sync (.wgvisemes sidecars next to the clips).
//
// Point it at a player (AudioStreamPlayer, 2D or 3D) and a target:
// - a MeshInstance3D with ARKit blendshapes (jawOpen, mouthFunnel, ...) or
//   viseme_<name> blendshapes (viseme_sil, viseme_PP, ... viseme_ou);
// - a Sprite2D: 5 mouth frames (rest, A, E, O, M) in its hframes/vframes,
//   or 5 textures in mouth_textures;
// - an AnimatedSprite2D: animations named rest, A, E, O, M, or frames 0..4
//   of its current animation.

#pragma once

#include "runtime_api.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <vector>

namespace godot {

class WaveGraphPlayback;

class WaveGraphLipSync : public Node {
	GDCLASS(WaveGraphLipSync, Node)

public:
	enum Shape {
		SHAPE_REST,
		SHAPE_A,
		SHAPE_E,
		SHAPE_O,
		SHAPE_M,
	};

private:
	NodePath player;
	NodePath target;
	float strength = 1.0f;
	float smoothing = 0.04f; // seconds (blendshapes)
	PackedInt32Array mouth_frames = PackedInt32Array();
	TypedArray<Texture2D> mouth_textures;

	// Resolved target.
	ObjectID target_id;
	int32_t target_kind = 0; // 0 none, 1 mesh ARKit, 2 mesh visemes, 3 Sprite2D, 4 AnimatedSprite2D
	std::vector<int32_t> blend_index; // per set entry: the mesh's blendshape index or -1
	std::vector<float> blend_now;
	int32_t shape_now = SHAPE_REST;
	int32_t viseme_now = 0;
	PackedFloat32Array weights_now;
	bool active_now = false;

	void _resolve_target();
	WaveGraphPlayback *_playback() const;
	void _apply(const wg_visemes &p_v, bool p_active, double p_delta);

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	WaveGraphLipSync();
	void _process(double p_delta) override;

	void set_player(const NodePath &p_path);
	NodePath get_player() const;
	void set_target(const NodePath &p_path);
	NodePath get_target() const;
	void set_strength(float p_strength);
	float get_strength() const;
	void set_smoothing(float p_seconds);
	float get_smoothing() const;
	void set_mouth_frames(const PackedInt32Array &p_frames);
	PackedInt32Array get_mouth_frames() const;
	void set_mouth_textures(const TypedArray<Texture2D> &p_textures);
	TypedArray<Texture2D> get_mouth_textures() const;

	// The last state read: {active, viseme, weights, jaw_open, shape}.
	Dictionary get_visemes() const;
	String get_mouth_shape() const; // rest, A, E, O or M
	static PackedStringArray get_viseme_names(int32_t p_set);
};

} // namespace godot
