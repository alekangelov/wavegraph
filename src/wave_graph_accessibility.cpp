// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — accessibility output stage (see wave_graph_accessibility.h).

#include "wave_graph_accessibility.h"

#include "audit.h"

#include <godot_cpp/classes/audio_server.hpp>

#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cstring>
#include <vector>

using namespace godot;

namespace {
std::atomic<wg_accessibility *> g_stage{ nullptr };
} // namespace

wg_accessibility *wgb::a11y_stage() {
	return g_stage.load(std::memory_order_acquire);
}

void wgb::set_a11y_stage(wg_accessibility *p_stage) {
	g_stage.store(p_stage, std::memory_order_release);
}

void AudioEffectWaveGraphAccessibilityInstance::_process(const void *p_src_buffer, AudioFrame *r_dst_buffer, int32_t p_frame_count) {
	wgb::AuditScope audit;
	const int32_t frames = std::max(p_frame_count, 0);
	if (r_dst_buffer != p_src_buffer) {
		std::memmove(r_dst_buffer, p_src_buffer, sizeof(AudioFrame) * size_t(frames));
	}
	// Surround buses: the fold and the profiles apply to the front pair.
	wg_accessibility *stage = own_stage ? own_stage : wgb::a11y_stage();
	if (pair != 0 || !stage || frames == 0) {
		return;
	}
	static_assert(sizeof(AudioFrame) == sizeof(float) * 2, "AudioFrame is interleaved stereo");
	wgapi.wg_accessibility_process(stage, reinterpret_cast<float *>(r_dst_buffer), frames);
}

void AudioEffectWaveGraphAccessibility::_bind_methods() {
	ClassDB::bind_method(D_METHOD("process_frames", "frames"), &AudioEffectWaveGraphAccessibility::process_frames);
}

PackedVector2Array AudioEffectWaveGraphAccessibility::process_frames(const PackedVector2Array &p_frames) {
	Ref<AudioEffectWaveGraphAccessibilityInstance> inst;
	inst.instantiate();
	inst->pair = 0;
	AudioServer *as = AudioServer::get_singleton();
	inst->own_stage = wgapi.wg_accessibility_create(as ? double(as->get_mix_rate()) : 48000.0);
	wg_accessibility_params p = {};
	p.struct_size = sizeof(p);
	wgapi.wg_accessibility_default_params(&p);
	if (wg_accessibility *shared = wgb::a11y_stage()) {
		wgapi.wg_accessibility_get(shared, &p);
	}
	wgapi.wg_accessibility_set(inst->own_stage, &p, 0.0f);
	PackedVector2Array out;
	out.resize(p_frames.size());
	std::vector<AudioFrame> buf(size_t(p_frames.size()));
	for (int64_t i = 0; i < p_frames.size(); i++) {
		buf[size_t(i)].left = p_frames[i].x;
		buf[size_t(i)].right = p_frames[i].y;
	}
	// In callbacks of 512 frames, as the audio server would.
	for (size_t at = 0; at < buf.size(); at += 512) {
		const int32_t n = int32_t(std::min<size_t>(512, buf.size() - at));
		inst->_process(buf.data() + at, buf.data() + at, n);
	}
	wgapi.wg_accessibility_destroy(inst->own_stage);
	inst->own_stage = nullptr;
	for (int64_t i = 0; i < p_frames.size(); i++) {
		out.set(i, Vector2(buf[size_t(i)].left, buf[size_t(i)].right));
	}
	return out;
}

Ref<AudioEffectInstance> AudioEffectWaveGraphAccessibility::_instantiate() {
	// Godot instantiates an effect once per channel pair of the bus, in pair
	// order (as AudioEffectWaveGraphSurround counts them).
	AudioServer *as = AudioServer::get_singleton();
	const int32_t pairs = as ? int32_t(as->get_speaker_mode()) + 1 : 1;
	Ref<AudioEffectWaveGraphAccessibilityInstance> inst;
	inst.instantiate();
	inst->pair = int32_t(next % uint32_t(std::max(1, pairs)));
	next++;
	return inst;
}
