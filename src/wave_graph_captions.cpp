// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — captions for accessibility.

#include "wave_graph_captions.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>

using namespace godot;



WaveGraphCaptions *WaveGraphCaptions::singleton = nullptr;

void WaveGraphCaptions::create_singleton() {
	if (!singleton) {
		singleton = memnew(WaveGraphCaptions);
		Engine::get_singleton()->register_singleton("WaveGraphCaptions", singleton);
	}
}

void WaveGraphCaptions::free_singleton() {
	if (singleton) {
		Engine::get_singleton()->unregister_singleton("WaveGraphCaptions");
		memdelete(singleton);
		singleton = nullptr;
	}
}

void WaveGraphCaptions::_bind_methods() {
	ClassDB::bind_method(D_METHOD("poll"), &WaveGraphCaptions::poll);
	ClassDB::bind_method(D_METHOD("ensure_hooked"), &WaveGraphCaptions::ensure_hooked);
	ClassDB::bind_method(D_METHOD("register_source", "source"), &WaveGraphCaptions::register_source);
	ClassDB::bind_method(D_METHOD("unregister_source", "id"), &WaveGraphCaptions::unregister_source);
	ClassDB::bind_method(D_METHOD("get_source", "id"), &WaveGraphCaptions::get_source);
	ClassDB::bind_method(D_METHOD("set_min_priority", "priority"), &WaveGraphCaptions::set_min_priority);
	ClassDB::bind_method(D_METHOD("get_min_priority"), &WaveGraphCaptions::get_min_priority);
	ClassDB::bind_static_method("WaveGraphCaptions", D_METHOD("get_dropped_count"), &WaveGraphCaptions::get_dropped_count);
	ClassDB::bind_static_method("WaveGraphCaptions", D_METHOD("format_text", "template", "value", "distance", "azimuth", "spatial"), &WaveGraphCaptions::format_text);
	ClassDB::bind_static_method("WaveGraphCaptions", D_METHOD("direction_word", "azimuth"), &WaveGraphCaptions::direction_word);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "min_priority"), "set_min_priority", "get_min_priority");

	ADD_SIGNAL(MethodInfo("caption", PropertyInfo(Variant::STRING, "text"), PropertyInfo(Variant::FLOAT, "direction_deg"), PropertyInfo(Variant::FLOAT, "loudness"),
			PropertyInfo(Variant::FLOAT, "duration"), PropertyInfo(Variant::OBJECT, "source")));
	ADD_SIGNAL(MethodInfo("caption_detailed", PropertyInfo(Variant::DICTIONARY, "info")));
}

String WaveGraphCaptions::direction_word(float p_azimuth) {
	return wgb::runtime_call("caption_direction_word", wgb::args(p_azimuth));
}

String WaveGraphCaptions::format_text(const String &p_template, float p_value, float p_distance, float p_azimuth, bool p_spatial) {
	return wgb::runtime_call("caption_format", wgb::args(p_template, p_value, p_distance, p_azimuth, p_spatial));
}

int32_t WaveGraphCaptions::poll() {
	int32_t emitted = 0;
	wg_caption e;
	// Bounded: captions pushed while we emit wait for the next poll.
	for (uint32_t n = 0; n < 64 && wgb::runtime_loaded() && wgapi.wg_caption_pop(wgb::rt(), &e); n++) {
		if (int32_t(e.priority) < min_priority) {
			continue;
		}
		e.text[sizeof(e.text) - 1] = 0;
		const String text = format_text(String::utf8(e.text), e.value, e.distance, e.azimuth, e.spatial);
		Object *source = get_source(e.source);
		float loudness = 1.0f;
		if (e.spatial) {
			if (source && source->has_method("get_caption_loudness")) {
				loudness = float(double(source->call("get_caption_loudness")));
			} else {
				// Inverse-distance like AudioStreamPlayer3D (unit size 10 m), muffled by occlusion.
				loudness = std::min(1.0f, 10.0f / std::max(e.distance, 0.01f)) * (1.0f - 0.5f * e.occlusion);
			}
		}
		const float direction = e.spatial ? e.azimuth : 0.0f;
		const float duration = e.duration_ms * 0.001f;
		emit_signal("caption", text, direction, loudness, duration, source);
		Dictionary info;
		info["text"] = text;
		info["direction_deg"] = direction;
		info["elevation_deg"] = e.elevation;
		info["distance"] = e.distance;
		info["occlusion"] = e.occlusion;
		info["room"] = e.room;
		info["loudness"] = loudness;
		info["duration"] = duration;
		info["priority"] = int32_t(e.priority);
		info["spatial"] = e.spatial != 0;
		info["source"] = source;
		emit_signal("caption_detailed", info);
		emitted++;
	}
	return emitted;
}

void WaveGraphCaptions::ensure_hooked() {
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	if (!tree) {
		return;
	}
	const Callable c = callable_mp(this, &WaveGraphCaptions::poll);
	if (!tree->is_connected("process_frame", c)) {
		tree->connect("process_frame", c);
	}
	hooked = true;
}

int32_t WaveGraphCaptions::register_source(Object *p_source) {
	ERR_FAIL_NULL_V(p_source, 0);
	ensure_hooked();
	const ObjectID id(p_source->get_instance_id());
	for (size_t i = 0; i < sources.size(); i++) {
		if (sources[i] == id) {
			return int32_t(i + 1);
		}
	}
	for (size_t i = 0; i < sources.size(); i++) {
		if (!sources[i].is_valid() || ObjectDB::get_instance(sources[i]) == nullptr) {
			sources[i] = id;
			return int32_t(i + 1);
		}
	}
	sources.push_back(id);
	return int32_t(sources.size()); // ids stay well under 2^24, exact as a float parameter
}

void WaveGraphCaptions::unregister_source(int32_t p_id) {
	if (p_id >= 1 && size_t(p_id) <= sources.size()) {
		sources[size_t(p_id - 1)] = ObjectID();
	}
}

Object *WaveGraphCaptions::get_source(int32_t p_id) const {
	if (p_id < 1 || size_t(p_id) > sources.size() || !sources[size_t(p_id - 1)].is_valid()) {
		return nullptr;
	}
	return ObjectDB::get_instance(sources[size_t(p_id - 1)]);
}

void WaveGraphCaptions::set_min_priority(int32_t p_priority) {
	min_priority = p_priority;
}

int32_t WaveGraphCaptions::get_min_priority() const {
	return min_priority;
}

int64_t WaveGraphCaptions::get_dropped_count() {
	return wgb::runtime_loaded() ? int64_t(wgapi.wg_caption_dropped_count()) : 0;
}
