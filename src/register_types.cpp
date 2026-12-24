// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — extension entry point. Loads the WaveGraph runtime
// first; without a matching runtime nothing is registered and the reason is
// printed once.

#include "host.h"
#include "live_link.h"
#include "live_server.h"
#include "reference_graph.h"
#include "runtime_api.h"
#include "wave_graph.h"
#include "wave_graph_captions.h"
#include "wave_graph_lipsync.h"
#include "wave_graph_dialogue.h"
#include "wave_graph_mixer.h"
#include "wave_graph_music.h"
#include "wave_graph_midi.h"
#include "wave_graph_objects.h"
#include "wave_graph_server.h"
#include "wave_graph_spatial.h"
#include "wave_graph_surround.h"
#include "wave_graph_accessibility.h"
#include "wave_graph_states.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <gdextension_interface.h>

using namespace godot;

static Ref<ResourceFormatLoaderWaveGraph> wavegraph_loader;
static Ref<ResourceFormatSaverWaveGraph> wavegraph_saver;
static WaveGraphMixer *wavegraph_mixer = nullptr;
static WaveGraphServer *wavegraph_server = nullptr;
static Ref<ResourceFormatLoaderWaveGraphMusic> wavemusic_loader;
static Ref<ResourceFormatSaverWaveGraphMusic> wavemusic_saver;
static bool registered = false;

// Streams, playbacks and bus effects. The audio server lets go of a stopped
// playback in its next update, and a game that quits has none left: it still
// holds some when the scene level unloads and releases them when it goes
// itself, reading their class. So these stay until the core level unloads,
// which is after the audio server. (Games crashed at exit now and then.)
GDExtensionInitializationLevel &class_level();
template <GDExtensionInitializationLevel *P_LEVEL>
struct ClassLevelAccess { // godot-cpp keeps it private; an explicit instantiation may name it
	friend GDExtensionInitializationLevel &class_level() { return *P_LEVEL; }
};
template struct ClassLevelAccess<&ClassDB::current_level>;

template <typename T>
static void register_audio_class() {
	const GDExtensionInitializationLevel level = class_level();
	class_level() = GDEXTENSION_INITIALIZATION_CORE;
	GDREGISTER_CLASS(T);
	class_level() = level;
}

static void initialize_wavegraph_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return; // initialized from CORE only so the main-loop callbacks register
	}
	String error;
	if (!wgb::load_runtime(error)) {
		UtilityFunctions::push_error(error);
		return;
	}
	registered = true;
	register_audio_class<WaveGraphPlayback>();
	register_audio_class<WaveGraph>();
	GDREGISTER_CLASS(WaveGraphLipSync);
	register_audio_class<WaveGraphReferencePlayback>();
	register_audio_class<WaveGraphReference>();
	GDREGISTER_CLASS(ResourceFormatLoaderWaveGraph);
	GDREGISTER_CLASS(ResourceFormatSaverWaveGraph);
	GDREGISTER_CLASS(WaveGraphMixSnapshot);
	GDREGISTER_CLASS(WaveGraphDuckRule);
	GDREGISTER_CLASS(WaveGraphMixSettings);
	GDREGISTER_CLASS(WaveGraphMixer);

	wavegraph_mixer = memnew(WaveGraphMixer);
	Engine::get_singleton()->register_singleton("WaveGraphMixer", wavegraph_mixer);
	GDREGISTER_CLASS(WaveGraphCaptions);
	WaveGraphCaptions::create_singleton();
	GDREGISTER_CLASS(WaveGraphDialogue);
	WaveGraphDialogue::create_singleton();
	// Global states and parameters: the project's definitions load now, so
	// graphs and music compiled later already see them.
	GDREGISTER_CLASS(WaveGraphStates);
	WaveGraphStates::register_settings();
	WaveGraphStates::create_singleton();
	register_audio_class<WaveGraphMusicPlayback>();
	register_audio_class<WaveGraphMusic>();
	GDREGISTER_CLASS(WaveGraphMidi);
	wgb::bind_midi_statics(); // WaveGraph.midi_event, render_midi, get_haptics (wave_graph_midi.cpp)
	GDREGISTER_CLASS(ResourceFormatLoaderWaveGraphMusic);
	GDREGISTER_CLASS(ResourceFormatSaverWaveGraphMusic);
	register_audio_class<WaveGraphServerPlayback>();
	register_audio_class<WaveGraphServerStream>();
	GDREGISTER_CLASS(WaveGraphServer);
	wavegraph_server = memnew(WaveGraphServer);
	GDREGISTER_CLASS(WaveGraphSpatial);
	WaveGraphSpatial::create_singleton();
	register_audio_class<WaveGraphSurroundPlayback>();
	register_audio_class<WaveGraphSurround>();
	register_audio_class<AudioEffectWaveGraphSurroundInstance>();
	register_audio_class<AudioEffectWaveGraphSurround>();
	register_audio_class<AudioEffectWaveGraphAccessibilityInstance>();
	register_audio_class<AudioEffectWaveGraphAccessibility>();
	register_audio_class<WaveGraphBinauralPlayback>();
	register_audio_class<WaveGraphBinaural>();
	register_audio_class<WaveGraphAmbisonicPlayback>();
	register_audio_class<WaveGraphAmbisonic>();
	GDREGISTER_CLASS(WaveGraphObjectOutput);

	wavegraph_loader.instantiate();
	ResourceLoader::get_singleton()->add_resource_format_loader(wavegraph_loader, true);
	wavegraph_saver.instantiate();
	ResourceSaver::get_singleton()->add_resource_format_saver(wavegraph_saver, true);
	wavemusic_loader.instantiate();
	ResourceLoader::get_singleton()->add_resource_format_loader(wavemusic_loader, true);
	wavemusic_saver.instantiate();
	ResourceSaver::get_singleton()->add_resource_format_saver(wavemusic_saver, true);

	live_server::register_settings();
	// The project's mix settings (categories, duck rules, HDR), applied when
	// the game starts. Not in the editor: its buses stay as authored.
	ProjectSettings *ps = ProjectSettings::get_singleton();
	const String mix_key = "wavegraph/mixing/settings";
	if (!ps->has_setting(mix_key)) {
		ps->set_setting(mix_key, "res://wavegraph_mix.tres");
	}
	ps->set_initial_value(mix_key, "res://wavegraph_mix.tres");
	Dictionary info;
	info["name"] = mix_key;
	info["type"] = Variant::STRING;
	info["hint"] = PROPERTY_HINT_FILE;
	info["hint_string"] = "*.tres,*.res";
	ps->add_property_info(info);
	if (!Engine::get_singleton()->is_editor_hint()) {
		wavegraph_mixer->apply_project_settings();
	}
}

static void uninitialize_wavegraph_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE || !registered) {
		return;
	}
	live_server::shutdown();
	live_link::shutdown();
	ResourceLoader::get_singleton()->remove_resource_format_loader(wavegraph_loader);
	wavegraph_loader.unref();
	ResourceSaver::get_singleton()->remove_resource_format_saver(wavegraph_saver);
	wavegraph_saver.unref();
	if (wavegraph_mixer) {
		Engine::get_singleton()->unregister_singleton("WaveGraphMixer");
		memdelete(wavegraph_mixer);
		wavegraph_mixer = nullptr;
	}
	WaveGraphDialogue::free_singleton();
	WaveGraphCaptions::free_singleton();
	if (wavegraph_server) {
		memdelete(wavegraph_server); // its voices and mixers: no player mixes them any more
		wavegraph_server = nullptr;
	}
	WaveGraphSpatial::free_singleton();
	WaveGraphStates::free_singleton();
	ResourceLoader::get_singleton()->remove_resource_format_loader(wavemusic_loader);
	wavemusic_loader.unref();
	ResourceSaver::get_singleton()->remove_resource_format_saver(wavemusic_saver);
	wavemusic_saver.unref();
	wgb::clear_host_cache();
	// The runtime itself stays: resources still alive at exit release into it.
	// Its streaming I/O thread doesn't: it would otherwise still run when the
	// library is torn down at process exit.
	wgapi.wg_stream_shutdown();
}

// Main-loop callbacks: the Live Link TCP endpoint of debug games starts once
// the game is up (before any graph plays) and is polled every frame on the
// main thread. Release exports never listen.
static void wavegraph_startup() {
	if (registered) {
		live_server::startup();
	}
}

static void wavegraph_frame() {
	if (registered) {
		live_server::frame();
		WaveGraphStates::frame(); // state_changed for changes made elsewhere (Live Link)
	}
}

static void wavegraph_shutdown() {
	if (registered) {
		live_server::shutdown();
	}
}

extern "C" {
GDExtensionBool GDE_EXPORT wavegraph_library_init(GDExtensionInterfaceGetProcAddress p_get_proc_address, GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization) {
	godot::GDExtensionBinding::InitObject init_obj(p_get_proc_address, p_library, r_initialization);

	init_obj.register_initializer(initialize_wavegraph_module);
	init_obj.register_terminator(uninitialize_wavegraph_module);
	init_obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_CORE);
	init_obj.register_startup_callback(&wavegraph_startup);
	init_obj.register_frame_callback(&wavegraph_frame);
	init_obj.register_shutdown_callback(&wavegraph_shutdown);

	return init_obj.init();
}
}
