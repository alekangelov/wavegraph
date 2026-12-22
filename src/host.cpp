// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — the runtime's host callbacks (wg_host).

#include "host.h"

#include "wave_graph.h"
#include "wave_graph_captions.h"
#include "wave_graph_music.h"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/classes/audio_stream_mp3.hpp>
#include <godot_cpp/classes/audio_stream_ogg_vorbis.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/classes/resource_uid.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

using namespace godot;

namespace wgb {

namespace {

constexpr double MAX_CLIP_SECONDS = 600.0; // guards against streams that never end
constexpr int32_t RENDER_CHUNK = 4096;

// Sub-graphs the runtime asked for stay loaded (and cached) while it may
// still read them, as a parent's dependency kept them before.
std::map<String, Ref<WaveGraph>> &subgraph_keepalive() {
	static std::map<String, Ref<WaveGraph>> map;
	return map;
}

void host_log(void *, int32_t p_level, const char *p_message) {
	const String message = String::utf8(p_message);
	if (p_level == WG_LOG_ERROR) {
		UtilityFunctions::push_error(message);
	} else if (p_level == WG_LOG_WARNING) {
		UtilityFunctions::push_warning(message);
	} else {
		UtilityFunctions::print(message);
	}
}

wg_clip *host_load_clip(void *, const char *p_path, double p_mix_rate, wg_text *r_error, int32_t *r_missing) {
	const String path = String::utf8(p_path);
	ResourceLoader *loader = ResourceLoader::get_singleton();
	Ref<AudioStream> stream;
	String error;
	if (loader->exists(path)) {
		stream = loader->load(path);
	} else if (FileAccess::file_exists(path)) {
		// Not imported: referenced in place, or packed raw by the export plugin.
		stream = load_raw_audio(path, error);
		if (stream.is_null()) {
			const CharString e = error.utf8();
			wgapi.wg_text_set(r_error, e.get_data(), size_t(e.length()));
			return nullptr;
		}
	} else {
		*r_missing = 1;
		return nullptr;
	}
	wg_clip *clip = prepare_clip(stream, p_mix_rate, error);
	if (!clip) {
		const CharString e = error.utf8();
		wgapi.wg_text_set(r_error, e.get_data(), size_t(e.length()));
		return clip;
	}
	attach_visemes(clip, path);
	return clip;
}

void host_canonical_path(void *, const char *p_path, wg_text *r_out) {
	String path = String::utf8(p_path).strip_edges();
	if (path.begins_with("uid://")) {
		ResourceUID *uids = ResourceUID::get_singleton();
		const int64_t id = uids->text_to_id(path);
		if (id != ResourceUID::INVALID_ID && uids->has_id(id)) {
			path = uids->get_id_path(id);
		}
	}
	if (!path.is_empty()) {
		path = path.simplify_path();
	}
	const CharString out = path.utf8();
	wgapi.wg_text_set(r_out, out.get_data(), size_t(out.length()));
}

wg_graph *host_load_graph(void *, const char *p_path, int32_t p_cached_only, int32_t *r_exists) {
	const String path = String::utf8(p_path);
	ResourceLoader *loader = ResourceLoader::get_singleton();
	*r_exists = loader->exists(path) ? 1 : 0;
	Ref<WaveGraph> g;
	if (p_cached_only) {
		if (loader->has_cached(path)) {
			g = loader->get_cached_ref(path);
		}
	} else if (*r_exists) {
		g = loader->load(path);
		if (g.is_valid()) {
			subgraph_keepalive()[path] = g;
		}
	}
	return g.is_valid() ? g->get_handle() : nullptr;
}

int32_t host_save_graph(void *, wg_graph *p_graph, const char *p_path, const char *p_text) {
	const String path = String::utf8(p_path);
	Ref<WaveGraph> res;
	WaveGraph *owner = p_graph ? WaveGraph::from_handle(p_graph) : nullptr;
	if (owner) {
		res = Ref<WaveGraph>(owner);
	} else {
		res.instantiate();
		if (res->from_text(String::utf8(p_text)) != OK) {
			return WG_ERR_PARSE;
		}
	}
	if (ResourceSaver::get_singleton()->save(res, path) != OK) {
		return WG_ERR_FAILED;
	}
	if (!owner) {
		// The new file replaces whatever the cache held for that path.
		Ref<WaveGraph> loaded = ResourceLoader::get_singleton()->load(path, "", ResourceLoader::CACHE_MODE_REPLACE);
		if (loaded.is_valid()) {
			subgraph_keepalive()[path] = loaded;
		}
	}
	return WG_OK;
}

void host_notify(void *, void *p_object_user, uint32_t p_flags) {
	Object *obj = static_cast<Object *>(p_object_user);
	if (WaveGraph *g = Object::cast_to<WaveGraph>(obj)) {
		if (p_flags & WG_NOTIFY_CHANGED) {
			g->emit_changed();
		}
		if (p_flags & WG_NOTIFY_STRUCTURE) {
			g->emit_signal("graph_changed");
		}
		if (p_flags & WG_NOTIFY_PROPERTY_LIST) {
			g->notify_property_list_changed();
		}
	} else if (WaveGraphMusic *m = Object::cast_to<WaveGraphMusic>(obj)) {
		if (p_flags & WG_NOTIFY_CHANGED) {
			m->emit_changed();
		}
		if (p_flags & WG_NOTIFY_STRUCTURE) {
			m->emit_signal("music_changed");
		}
		if (p_flags & WG_NOTIFY_PROPERTY_LIST) {
			m->notify_property_list_changed();
		}
	}
}

// Node packs are GDExtensions that register a "WaveGraphPack..." singleton
// whose get_wavegraph_pack() returns the address of their WGPack.
int32_t host_list_packs(void *, wg_pack_source *r_out, int32_t p_max) {
	static std::vector<CharString> names;
	names.clear();
	Engine *engine = Engine::get_singleton();
	if (!engine) {
		return 0;
	}
	std::vector<const void *> packs;
	const PackedStringArray singletons = engine->get_singleton_list();
	for (int64_t i = 0; i < singletons.size(); i++) {
		const String name = singletons[i];
		if (!name.begins_with("WaveGraphPack")) {
			continue;
		}
		Object *obj = engine->get_singleton(name);
		const void *pack = nullptr;
		if (obj && obj->has_method("get_wavegraph_pack")) {
			pack = reinterpret_cast<const void *>(intptr_t(int64_t(obj->call("get_wavegraph_pack"))));
		}
		names.push_back(name.utf8());
		packs.push_back(pack);
	}
	const int32_t n = int32_t(names.size());
	for (int32_t i = 0; i < n && i < p_max; i++) {
		r_out[i].name = names[size_t(i)].get_data();
		r_out[i].pack = packs[size_t(i)];
	}
	return n;
}

void host_captions_needed(void *) {
	if (WaveGraphCaptions::get_singleton()) {
		WaveGraphCaptions::get_singleton()->ensure_hooked();
	}
}

} // namespace

wg_host make_host() {
	wg_host h = {};
	h.struct_size = sizeof(wg_host);
	h.log = &host_log;
	h.load_clip = &host_load_clip;
	h.canonical_path = &host_canonical_path;
	h.load_graph = &host_load_graph;
	h.save_graph = &host_save_graph;
	h.notify = &host_notify;
	h.list_packs = &host_list_packs;
	h.captions_needed = &host_captions_needed;
	return h;
}

void clear_host_cache() {
	subgraph_keepalive().clear();
}

void attach_visemes(wg_clip *p_clip, const String &p_path) {
	// Lip sync: <clip>.wgvisemes next to the clip loads with it. In an
	// exported game only the imported audio exists (add *.wgvisemes to the
	// export filter), so the hash is checked only where the source file is.
	const String side = p_path + String(".wgvisemes");
	if (!p_clip || !FileAccess::file_exists(side)) {
		return;
	}
	const PackedByteArray text = FileAccess::get_file_as_bytes(side);
	PackedByteArray source;
	if (FileAccess::file_exists(p_path)) {
		source = FileAccess::get_file_as_bytes(p_path);
	}
	std::string t(reinterpret_cast<const char *>(text.ptr()), size_t(text.size()));
	Text why;
	const int32_t err = wgapi.wg_clip_attach_visemes(p_clip, t.c_str(), source.size() ? source.ptr() : nullptr, size_t(source.size()), why.get());
	if (err != WG_OK) {
		UtilityFunctions::push_warning(p_path + String(": lip sync not used: ") + why.string());
	}
}

Ref<AudioStream> load_raw_audio(const String &p_path, String &r_error) {
	const String ext = p_path.get_extension().to_lower();
	if (ext == "flac") {
		r_error = "FLAC from outside the project can't be decoded in the game. Put it in the project so Godot imports it (WaveGraph Studio: Build > Collect Samples into Project).";
		return Ref<AudioStream>();
	}
	const PackedByteArray bytes = FileAccess::get_file_as_bytes(p_path);
	if (bytes.is_empty()) {
		r_error = "can't read the file.";
		return Ref<AudioStream>();
	}
	Ref<AudioStream> stream;
	if (ext == "wav") {
		stream = AudioStreamWAV::load_from_buffer(bytes);
	} else if (ext == "ogg") {
		stream = AudioStreamOggVorbis::load_from_buffer(bytes);
	} else if (ext == "mp3") {
		Ref<AudioStreamMP3> mp3;
		mp3.instantiate();
		mp3->set_data(bytes);
		stream = mp3;
	} else {
		r_error = "not an audio file WaveGraph can decode (wav, ogg, mp3).";
		return Ref<AudioStream>();
	}
	if (stream.is_null() || !(stream->get_length() > 0.0)) {
		r_error = "can't decode the file.";
		return Ref<AudioStream>();
	}
	stream->set_path_cache(p_path); // names the clip in diagnostics
	return stream;
}

wg_clip *prepare_clip(const Ref<AudioStream> &p_stream, double p_mix_rate, String &r_error) {
	if (p_stream.is_null()) {
		r_error = "empty clip slot";
		return nullptr;
	}
	const String name = p_stream->get_path().is_empty() ? String("<unnamed ") + p_stream->get_class() + String(">") : p_stream->get_path();
	const double length = p_stream->get_length();
	if (!(length > 0.0) || length > MAX_CLIP_SECONDS) {
		r_error = name + String(": not a finite clip (length ") + String::num(length, 3) + String(" s). Use an imported audio file.");
		return nullptr;
	}
	// A looping WAV would render forever; clips loop under graph control instead.
	Ref<AudioStream> source = p_stream;
	Ref<AudioStreamWAV> wav = p_stream;
	if (wav.is_valid() && wav->get_loop_mode() != AudioStreamWAV::LOOP_DISABLED) {
		Ref<AudioStreamWAV> copy = wav->duplicate();
		copy->set_loop_mode(AudioStreamWAV::LOOP_DISABLED);
		source = copy;
	}
	Ref<AudioStreamPlayback> playback = source->instantiate_playback();
	if (playback.is_null()) {
		r_error = name + String(": the stream has no playback.");
		return nullptr;
	}
	// Godot's resampler scales by the engine's playback speed; undo that so the
	// rendered clip always has its true pitch and duration.
	double speed_scale = AudioServer::get_singleton()->get_playback_speed_scale();
	if (!(speed_scale > 0.0)) {
		speed_scale = 1.0;
	}
	const float rate_scale = float(1.0 / speed_scale);
	const double source_rate = wav.is_valid() ? double(wav->get_mix_rate()) : p_mix_rate;
	const int64_t expected = int64_t(std::ceil(length * p_mix_rate));
	const int64_t limit = expected + int64_t(p_mix_rate); // a little slack past the reported length
	std::vector<float> samples;
	samples.reserve(size_t(expected) * 2);
	playback->start(0.0);
	int64_t total = 0;
	while (total < limit) {
		const int32_t want = int32_t(std::min<int64_t>(RENDER_CHUNK, limit - total));
		PackedVector2Array chunk = playback->mix_audio(rate_scale, want);
		const int64_t got = chunk.size();
		const Vector2 *ptr = chunk.ptr();
		for (int64_t i = 0; i < got; i++) {
			samples.push_back(ptr[i].x);
			samples.push_back(ptr[i].y);
		}
		total += got;
		if (got < want || !playback->is_playing()) {
			break;
		}
	}
	playback->stop();
	if (total > expected) {
		total = expected; // trailing padding beyond the reported length
	}
	if (total <= 0) {
		r_error = name + String(": rendered no audio. The format may be unsupported.");
		return nullptr;
	}
	// A mono source (a mono WAV, or any clip whose two channels are identical)
	// is measured as one channel.
	bool mono = wav.is_valid() && !wav->is_stereo();
	if (!wav.is_valid()) {
		mono = true;
		for (int64_t f = 0; f < total && mono; f++) {
			mono = samples[size_t(f) * 2] == samples[size_t(f) * 2 + 1];
		}
	}
	const CharString n = name.utf8();
	return wgapi.wg_clip_create(samples.data(), total, p_mix_rate, source_rate, mono ? 1 : 0, n.get_data());
}

} // namespace wgb
