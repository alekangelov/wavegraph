// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — accessibility output stage (docs/mixing.md
// "Accessibility"; the DSP is the runtime's wg_accessibility).
//
// AudioEffectWaveGraphAccessibility runs the mixer's one accessibility stage
// (mono fold, balance, hearing-profile EQ and dynamics) on the bus it sits
// on. WaveGraphMixer puts it on the Master bus (last) the first time
// accessibility does anything and drives its parameters every frame; the
// audio thread only reads the stage pointer and calls
// wg_accessibility_process (no allocation, no locks).

#pragma once

#include "runtime_api.h"

#include <godot_cpp/classes/audio_effect.hpp>
#include <godot_cpp/classes/audio_effect_instance.hpp>
#include <godot_cpp/classes/audio_frame.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

#include <atomic>

namespace godot {

class AudioEffectWaveGraphAccessibility;

class AudioEffectWaveGraphAccessibilityInstance : public AudioEffectInstance {
	GDCLASS(AudioEffectWaveGraphAccessibilityInstance, AudioEffectInstance)

	friend class AudioEffectWaveGraphAccessibility;
	int32_t pair = 0; // the bus's channel pair this instance runs on (0: front L/R)
	wg_accessibility *own_stage = nullptr; // process_frames(): a private stage instead of the mixer's

protected:
	static void _bind_methods() {}

public:
	void _process(const void *p_src_buffer, AudioFrame *r_dst_buffer, int32_t p_frame_count) override;
	bool _process_silence() const override { return true; } // tails of the compressor and EQ
};

class AudioEffectWaveGraphAccessibility : public AudioEffect {
	GDCLASS(AudioEffectWaveGraphAccessibility, AudioEffect)

	uint32_t next = 0;

protected:
	static void _bind_methods();

public:
	Ref<AudioEffectInstance> _instantiate() override;
	// Runs frames through a front-pair instance of this effect, off the audio
	// thread, for tests and tools: a private stage set to the mixer stage's
	// current parameters (no ramp), so a playing bus is never disturbed.
	PackedVector2Array process_frames(const PackedVector2Array &p_frames);
};

} // namespace godot

namespace wgb {

// The process-wide stage the effect runs (null until the mixer makes one).
wg_accessibility *a11y_stage();
void set_a11y_stage(wg_accessibility *p_stage);

} // namespace wgb
