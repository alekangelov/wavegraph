// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — captions for accessibility.
//
// A Caption node pushes a caption from the audio thread into the runtime's
// bounded, lock-free queue (no allocation, no locks). On the main thread the
// WaveGraphCaptions singleton drains the queue once per frame, formats the
// text and emits caption(text, direction_deg, loudness, duration, source).

#pragma once

#include "runtime_api.h"

#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/core/object_id.hpp>

#include <cstdint>
#include <vector>

namespace godot {

class WaveGraphCaptions : public Object {
	GDCLASS(WaveGraphCaptions, Object)

	static WaveGraphCaptions *singleton;
	std::vector<ObjectID> sources; // source id - 1 -> object
	int32_t min_priority = 0;
	bool hooked = false;

protected:
	static void _bind_methods();

public:
	static WaveGraphCaptions *get_singleton() { return singleton; }
	static void create_singleton();
	static void free_singleton();

	// Drains the queue and emits the signals. Called every frame once a graph
	// with Caption nodes has played; call it yourself to get captions sooner.
	int32_t poll();
	// Connects poll() to the SceneTree's process_frame (main thread).
	void ensure_hooked();

	// Emitters register themselves so captions can name their source.
	int32_t register_source(Object *p_source);
	void unregister_source(int32_t p_id);
	Object *get_source(int32_t p_id) const;

	void set_min_priority(int32_t p_priority);
	int32_t get_min_priority() const;
	static int64_t get_dropped_count();
	// Formats a caption template: {input}, {distance}, {direction}.
	static String format_text(const String &p_template, float p_value, float p_distance, float p_azimuth, bool p_spatial);
	static String direction_word(float p_azimuth);
};

} // namespace godot
