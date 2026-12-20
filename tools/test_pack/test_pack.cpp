// WaveGraph test node pack: a second GDExtension that adds two trivial nodes
// through the C SDK (include/wavegraph/wavegraph_sdk.h), so CI exercises the pack
// loader without WaveGraph Pro. It also registers a pack built for a wrong
// SDK version, which WaveGraph must refuse. Tests only; never shipped.
// Checked by demo/tests/step25_node_pack.gd.
// SPDX-License-Identifier: Apache-2.0

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

#include "wavegraph/wavegraph_sdk.h"

using namespace godot;

namespace {

// --- Test Gain: audio in, times a linear gain, audio out. ---

const WGPin gain_inputs[] = {
	{ "audio", "Audio", WG_PIN_AUDIO, "", 0.0f, 0.0f, 0.0f },
	{ "gain", "Gain", WG_PIN_FLOAT, "linear", 0.5f, 0.0f, 4.0f },
};
const WGPin gain_outputs[] = {
	{ "audio", "Audio", WG_PIN_AUDIO, "", 0.0f, 0.0f, 0.0f },
};

struct GainState {
	int32_t unused;
};

void gain_process(void *, const WGHost *p_host, WGContext *p_ctx, int32_t p_frames) {
	int32_t live = 0;
	const float *in = p_host->audio_in(p_ctx, 0, &live);
	float *out = p_host->audio_out(p_ctx, 0);
	const float gain = p_host->value_in(p_ctx, 1);
	if (!in) {
		live = 0;
	}
	for (int32_t i = 0; i < p_frames * 2; i++) {
		out[i] = i < live * 2 ? in[i] * gain : 0.0f;
	}
	p_host->set_audio_live(p_ctx, 0, live);
}

// --- Test Impulse: on Play, one sample at Level, then Done one frame later. ---

const WGPin impulse_inputs[] = {
	{ "play", "Play", WG_PIN_TRIGGER, "", 0.0f, 0.0f, 0.0f },
	{ "level", "Level", WG_PIN_FLOAT, "linear", 1.0f, 0.0f, 1.0f },
};
const WGPin impulse_outputs[] = {
	{ "audio", "Audio", WG_PIN_AUDIO, "", 0.0f, 0.0f, 0.0f },
	{ "done", "Done", WG_PIN_TRIGGER, "", 0.0f, 0.0f, 0.0f },
};

struct ImpulseState {
	int32_t pending;
};

void impulse_reset(void *p_state) {
	static_cast<ImpulseState *>(p_state)->pending = 0;
}

void impulse_trigger(void *p_state, const WGHost *, WGContext *, int32_t p_pin) {
	if (p_pin == 0) {
		static_cast<ImpulseState *>(p_state)->pending = 1;
	}
}

void impulse_process(void *p_state, const WGHost *p_host, WGContext *p_ctx, int32_t p_frames) {
	ImpulseState &s = *static_cast<ImpulseState *>(p_state);
	float *out = p_host->audio_out(p_ctx, 0);
	for (int32_t i = 0; i < p_frames * 2; i++) {
		out[i] = 0.0f;
	}
	if (s.pending && p_frames > 0) {
		const float level = p_host->value_in(p_ctx, 1);
		out[0] = level;
		out[1] = level;
		p_host->set_audio_live(p_ctx, 0, 1);
		p_host->fire(p_ctx, 1, 1);
		s.pending = 0;
	} else {
		p_host->set_audio_live(p_ctx, 0, 0);
	}
}

int32_t impulse_active(const void *p_state) {
	return static_cast<const ImpulseState *>(p_state)->pending;
}

const WGNode test_nodes[] = {
	{ "testpack_gain", "Test Gain", "Mix", "Test pack: scales audio by Gain.",
			gain_inputs, 2, gain_outputs, 1,
			"{}", nullptr, 0,
			sizeof(GainState),
			nullptr, nullptr, nullptr, nullptr, gain_process, nullptr, nullptr },
	{ "testpack_impulse", "Test Impulse", "Source", "Test pack: one sample at Level when played, then Done.",
			impulse_inputs, 2, impulse_outputs, 2,
			"{\"level\": 1.0}", nullptr, 0,
			sizeof(ImpulseState),
			nullptr, nullptr, impulse_reset, impulse_trigger, impulse_process, impulse_active, nullptr },
};

const WGPack test_pack = { WG_SDK_ABI_VERSION, "WaveGraph Test Pack", "1.0", test_nodes, 2 };

// Same nodes under other ids, claiming a future SDK version: must be refused.
const WGNode bad_nodes[] = {
	{ "testpack_bad_abi", "Bad ABI", "Mix", "Must never load.",
			gain_inputs, 2, gain_outputs, 1,
			"{}", nullptr, 0,
			sizeof(GainState),
			nullptr, nullptr, nullptr, nullptr, gain_process, nullptr, nullptr },
};

const WGPack bad_abi_pack = { WG_SDK_ABI_VERSION + 1000, "WaveGraph Test Pack (bad ABI)", "1.0", bad_nodes, 1 };

} // namespace

class WaveGraphTestPack : public Object {
	GDCLASS(WaveGraphTestPack, Object);

	const WGPack *pack = &test_pack;

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("get_wavegraph_pack"), &WaveGraphTestPack::get_wavegraph_pack);
	}

public:
	void set_pack(const WGPack *p_pack) { pack = p_pack; }
	int64_t get_wavegraph_pack() const { return int64_t(reinterpret_cast<intptr_t>(pack)); }
};

namespace {

WaveGraphTestPack *good = nullptr;
WaveGraphTestPack *bad = nullptr;

void initialize_test_pack(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	GDREGISTER_CLASS(WaveGraphTestPack);
	good = memnew(WaveGraphTestPack);
	bad = memnew(WaveGraphTestPack);
	bad->set_pack(&bad_abi_pack);
	Engine::get_singleton()->register_singleton("WaveGraphPackTest", good);
	Engine::get_singleton()->register_singleton("WaveGraphPackTestBadAbi", bad);
}

void uninitialize_test_pack(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	Engine::get_singleton()->unregister_singleton("WaveGraphPackTest");
	Engine::get_singleton()->unregister_singleton("WaveGraphPackTestBadAbi");
	memdelete(good);
	memdelete(bad);
	good = nullptr;
	bad = nullptr;
}

} // namespace

extern "C" {
GDExtensionBool GDE_EXPORT wavegraph_testpack_init(GDExtensionInterfaceGetProcAddress p_get_proc_address, GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization) {
	godot::GDExtensionBinding::InitObject init_obj(p_get_proc_address, p_library, r_initialization);
	init_obj.register_initializer(initialize_test_pack);
	init_obj.register_terminator(uninitialize_test_pack);
	init_obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return init_obj.init();
}
}
