// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — WaveGraphLipSync (see wave_graph_lipsync.h).

#include "wave_graph_lipsync.h"

#include "wave_graph.h"

#include <godot_cpp/classes/animated_sprite2d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/sprite2d.hpp>
#include <godot_cpp/classes/sprite_frames.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <cmath>

using namespace godot;

namespace {

const char *const SHAPE_NAMES[5] = { "rest", "A", "E", "O", "M" };

enum {
	KIND_NONE,
	KIND_MESH_ARKIT,
	KIND_MESH_VISEMES,
	KIND_SPRITE,
	KIND_ANIMATED,
};

} // namespace

WaveGraphLipSync::WaveGraphLipSync() {
	weights_now.resize(WG_VISEME_COUNT);
	weights_now.fill(0.0f);
	weights_now.set(0, 1.0f);
}

void WaveGraphLipSync::_notification(int p_what) {
	if (p_what == NOTIFICATION_READY) {
		_resolve_target();
		set_process(!Engine::get_singleton()->is_editor_hint());
	}
}

void WaveGraphLipSync::_resolve_target() {
	target_id = ObjectID();
	target_kind = KIND_NONE;
	blend_index.clear();
	blend_now.clear();
	if (!is_inside_tree() || target.is_empty()) {
		return;
	}
	Node *n = get_node_or_null(target);
	if (!n) {
		return;
	}
	target_id = n->get_instance_id();
	if (MeshInstance3D *m = Object::cast_to<MeshInstance3D>(n)) {
		// ARKit names first, then viseme_<name>.
		for (int pass = 0; pass < 2 && target_kind == KIND_NONE; pass++) {
			const int32_t set = pass == 0 ? WG_VISEME_SET_ARKIT : WG_VISEME_SET_STANDARD;
			const int32_t count = wgapi.wg_viseme_set_size(set);
			std::vector<int32_t> idx(size_t(count), -1);
			int32_t found = 0;
			for (int32_t i = 0; i < count; i++) {
				String name = String(wgapi.wg_viseme_name(set, i));
				if (pass == 1) {
					name = String("viseme_") + name;
				}
				idx[size_t(i)] = m->find_blend_shape_by_name(StringName(name));
				found += idx[size_t(i)] >= 0 ? 1 : 0;
			}
			if (found > 0) {
				target_kind = pass == 0 ? KIND_MESH_ARKIT : KIND_MESH_VISEMES;
				blend_index = idx;
				blend_now.assign(idx.size(), 0.0f);
			}
		}
	} else if (Object::cast_to<AnimatedSprite2D>(n)) {
		target_kind = KIND_ANIMATED;
	} else if (Object::cast_to<Sprite2D>(n)) {
		target_kind = KIND_SPRITE;
	}
}

WaveGraphPlayback *WaveGraphLipSync::_playback() const {
	if (player.is_empty() || !is_inside_tree()) {
		return nullptr;
	}
	Node *p = get_node_or_null(player);
	if (!p) {
		return nullptr;
	}
	// get_stream_playback() complains while the player is stopped.
	if (p->has_method("has_stream_playback")) {
		if (!bool(p->call("has_stream_playback"))) {
			return nullptr;
		}
	} else if (!bool(p->get("playing"))) {
		return nullptr;
	}
	const Variant pb = p->call("get_stream_playback");
	return Object::cast_to<WaveGraphPlayback>(pb.operator Object *());
}

void WaveGraphLipSync::_process(double p_delta) {
	wg_visemes v = wg_visemes();
	v.struct_size = sizeof(wg_visemes);
	v.weights[WG_VISEME_SIL] = 1.0f;
	bool active = false;
	if (WaveGraphPlayback *pb = _playback()) {
		active = pb->read_visemes(v);
	}
	_apply(v, active, p_delta);
}

void WaveGraphLipSync::_apply(const wg_visemes &p_v, bool p_active, double p_delta) {
	for (int i = 0; i < WG_VISEME_COUNT; i++) {
		weights_now.set(i, p_v.weights[i]);
	}
	const bool changed = p_v.viseme != viseme_now || p_active != active_now;
	viseme_now = p_v.viseme;
	active_now = p_active;

	// 5-shape choice, with a little hysteresis so the mouth doesn't flicker.
	float s5[5];
	wgapi.wg_visemes_map(&p_v, WG_VISEME_SET_SIMPLE5, s5, 5);
	int32_t best = 0;
	for (int i = 1; i < 5; i++) {
		if (s5[i] > s5[best]) {
			best = i;
		}
	}
	if (best != shape_now && s5[best] < s5[shape_now] + 0.1f) {
		best = shape_now;
	}
	shape_now = best;

	Object *obj = ObjectDB::get_instance(target_id);
	Node *n = Object::cast_to<Node>(obj);
	if (n && target_kind != KIND_NONE) {
		if (target_kind == KIND_MESH_ARKIT || target_kind == KIND_MESH_VISEMES) {
			MeshInstance3D *m = Object::cast_to<MeshInstance3D>(n);
			const int32_t set = target_kind == KIND_MESH_ARKIT ? WG_VISEME_SET_ARKIT : WG_VISEME_SET_STANDARD;
			float w[64] = {};
			const int32_t count = wgapi.wg_visemes_map(&p_v, set, w, 64);
			const float k = smoothing > 0.0f ? float(1.0 - std::exp(-p_delta / double(smoothing))) : 1.0f;
			for (int32_t i = 0; i < count && size_t(i) < blend_index.size(); i++) {
				if (blend_index[size_t(i)] < 0) {
					continue;
				}
				blend_now[size_t(i)] += (w[i] * strength - blend_now[size_t(i)]) * k;
				m->set_blend_shape_value(blend_index[size_t(i)], blend_now[size_t(i)]);
			}
		} else if (target_kind == KIND_SPRITE) {
			Sprite2D *s = Object::cast_to<Sprite2D>(n);
			if (mouth_textures.size() >= 5) {
				Ref<Texture2D> tex = mouth_textures[shape_now];
				if (tex.is_valid() && s->get_texture() != tex) {
					s->set_texture(tex);
				}
			} else {
				const int32_t frame = mouth_frames.size() >= 5 ? mouth_frames[shape_now] : shape_now;
				if (frame >= 0 && frame < s->get_hframes() * s->get_vframes() && s->get_frame() != frame) {
					s->set_frame(frame);
				}
			}
		} else if (target_kind == KIND_ANIMATED) {
			AnimatedSprite2D *a = Object::cast_to<AnimatedSprite2D>(n);
			Ref<SpriteFrames> frames = a->get_sprite_frames();
			const StringName anim(SHAPE_NAMES[shape_now]);
			if (frames.is_valid() && frames->has_animation(anim)) {
				if (a->get_animation() != anim) {
					a->set_animation(anim);
					a->set_frame(0);
				}
			} else {
				const int32_t frame = mouth_frames.size() >= 5 ? mouth_frames[shape_now] : shape_now;
				if (a->get_frame() != frame) {
					a->set_frame(frame);
				}
			}
		}
	}
	if (changed) {
		emit_signal("visemes_changed", String(wgapi.wg_viseme_name(WG_VISEME_SET_STANDARD, viseme_now)), weights_now);
	}
}

void WaveGraphLipSync::set_player(const NodePath &p_path) {
	player = p_path;
}

NodePath WaveGraphLipSync::get_player() const {
	return player;
}

void WaveGraphLipSync::set_target(const NodePath &p_path) {
	target = p_path;
	_resolve_target();
}

NodePath WaveGraphLipSync::get_target() const {
	return target;
}

void WaveGraphLipSync::set_strength(float p_strength) {
	strength = p_strength;
}

float WaveGraphLipSync::get_strength() const {
	return strength;
}

void WaveGraphLipSync::set_smoothing(float p_seconds) {
	smoothing = p_seconds < 0.0f ? 0.0f : p_seconds;
}

float WaveGraphLipSync::get_smoothing() const {
	return smoothing;
}

void WaveGraphLipSync::set_mouth_frames(const PackedInt32Array &p_frames) {
	mouth_frames = p_frames;
}

PackedInt32Array WaveGraphLipSync::get_mouth_frames() const {
	return mouth_frames;
}

void WaveGraphLipSync::set_mouth_textures(const TypedArray<Texture2D> &p_textures) {
	mouth_textures = p_textures;
}

TypedArray<Texture2D> WaveGraphLipSync::get_mouth_textures() const {
	return mouth_textures;
}

Dictionary WaveGraphLipSync::get_visemes() const {
	Dictionary d;
	d["active"] = active_now;
	d["viseme"] = String(wgapi.wg_viseme_name(WG_VISEME_SET_STANDARD, viseme_now));
	d["weights"] = weights_now;
	d["shape"] = String(SHAPE_NAMES[shape_now]);
	return d;
}

String WaveGraphLipSync::get_mouth_shape() const {
	return String(SHAPE_NAMES[shape_now]);
}

PackedStringArray WaveGraphLipSync::get_viseme_names(int32_t p_set) {
	PackedStringArray out;
	const int32_t n = wgapi.wg_viseme_set_size(p_set);
	for (int32_t i = 0; i < n; i++) {
		out.push_back(String(wgapi.wg_viseme_name(p_set, i)));
	}
	return out;
}

void WaveGraphLipSync::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_player", "path"), &WaveGraphLipSync::set_player);
	ClassDB::bind_method(D_METHOD("get_player"), &WaveGraphLipSync::get_player);
	ClassDB::bind_method(D_METHOD("set_target", "path"), &WaveGraphLipSync::set_target);
	ClassDB::bind_method(D_METHOD("get_target"), &WaveGraphLipSync::get_target);
	ClassDB::bind_method(D_METHOD("set_strength", "strength"), &WaveGraphLipSync::set_strength);
	ClassDB::bind_method(D_METHOD("get_strength"), &WaveGraphLipSync::get_strength);
	ClassDB::bind_method(D_METHOD("set_smoothing", "seconds"), &WaveGraphLipSync::set_smoothing);
	ClassDB::bind_method(D_METHOD("get_smoothing"), &WaveGraphLipSync::get_smoothing);
	ClassDB::bind_method(D_METHOD("set_mouth_frames", "frames"), &WaveGraphLipSync::set_mouth_frames);
	ClassDB::bind_method(D_METHOD("get_mouth_frames"), &WaveGraphLipSync::get_mouth_frames);
	ClassDB::bind_method(D_METHOD("set_mouth_textures", "textures"), &WaveGraphLipSync::set_mouth_textures);
	ClassDB::bind_method(D_METHOD("get_mouth_textures"), &WaveGraphLipSync::get_mouth_textures);
	ClassDB::bind_method(D_METHOD("get_visemes"), &WaveGraphLipSync::get_visemes);
	ClassDB::bind_method(D_METHOD("get_mouth_shape"), &WaveGraphLipSync::get_mouth_shape);
	ClassDB::bind_static_method("WaveGraphLipSync", D_METHOD("get_viseme_names", "set"), &WaveGraphLipSync::get_viseme_names, DEFVAL(0));

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "player", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "AudioStreamPlayer,AudioStreamPlayer2D,AudioStreamPlayer3D"), "set_player", "get_player");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "target", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "MeshInstance3D,Sprite2D,AnimatedSprite2D"), "set_target", "get_target");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "strength", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_strength", "get_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "smoothing", PROPERTY_HINT_RANGE, "0,0.3,0.005,suffix:s"), "set_smoothing", "get_smoothing");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_INT32_ARRAY, "mouth_frames"), "set_mouth_frames", "get_mouth_frames");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "mouth_textures", PROPERTY_HINT_ARRAY_TYPE, "Texture2D"), "set_mouth_textures", "get_mouth_textures");

	ADD_SIGNAL(MethodInfo("visemes_changed", PropertyInfo(Variant::STRING, "viseme"), PropertyInfo(Variant::PACKED_FLOAT32_ARRAY, "weights")));
}
