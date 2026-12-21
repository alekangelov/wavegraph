// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — multichannel output (see wave_graph_surround.h).

#include "wave_graph_surround.h"

#include "audit.h"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

using namespace godot;

namespace {

// One feed per surround bus: the playback writes a mix step's channels on
// the audio thread, the bus effect's channel pairs read them in the same
// step (Godot mixes every playback before it runs the buses' effects).
constexpr int32_t FEEDS = 4;
constexpr int32_t FEED_FRAMES = 4096;

struct Feed {
	float data[FEED_FRAMES * WG_MAX_CHANNELS];
	std::atomic<int32_t> frames{ 0 };
	std::atomic<int32_t> channels{ 0 };
	std::atomic<uint32_t> serial{ 0 }; // bumped by every write
	std::atomic<uint32_t> consumed{ 0 }; // the serial the effect's last pair read
};

Feed g_feeds[FEEDS];

Feed &feed_at(int32_t p_index) {
	return g_feeds[std::clamp(p_index, 0, FEEDS - 1)];
}

} // namespace

// ---------------------------------------------------------------------------
// Playback

WaveGraphSurroundPlayback::~WaveGraphSurroundPlayback() {
	if (voice) {
		wgapi.wg_voice_destroy(voice);
		voice = nullptr;
	}
}

void WaveGraphSurroundPlayback::_start(double p_from_pos) {
	if (!voice) {
		return;
	}
	layout = stream.is_valid() && stream->force_layout >= 0 ? stream->force_layout : WaveGraphSurround::output_layout();
	wgapi.wg_pan_state_reset(&pan_state);
	wgapi.wg_voice_start(voice);
}

void WaveGraphSurroundPlayback::_stop() {
	if (voice) {
		wgapi.wg_voice_stop(voice);
	}
}

bool WaveGraphSurroundPlayback::_is_playing() const {
	return voice && wgapi.wg_voice_is_playing(voice);
}

double WaveGraphSurroundPlayback::_get_playback_position() const {
	return voice ? wgapi.wg_voice_position(voice) : 0.0;
}

int32_t WaveGraphSurroundPlayback::_mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) {
	wgb::AuditScope audit;
	if (!voice || !stream.is_valid() || p_frames <= 0) {
		return 0;
	}
	const wg_pan pan = stream->pan();
	const int32_t n = wgapi.wg_layout_channels(layout);
	if (n <= 2 || p_frames > FEED_FRAMES) {
		// Stereo out: the bed unchanged, or the source panned in stereo.
		return wgapi.wg_voice_mix_multi(voice, reinterpret_cast<float *>(p_buffer), p_frames, p_rate_scale, WG_LAYOUT_STEREO, &pan, &pan_state);
	}
	Feed &f = feed_at(stream->feed);
	const int32_t got = wgapi.wg_voice_mix_multi(voice, f.data, p_frames, p_rate_scale, layout, &pan, &pan_state);
	for (int32_t i = 0; i < p_frames; i++) {
		p_buffer[i].left = f.data[size_t(i) * size_t(n)];
		p_buffer[i].right = f.data[size_t(i) * size_t(n) + 1];
	}
	f.frames.store(p_frames, std::memory_order_relaxed);
	f.channels.store(n, std::memory_order_relaxed);
	f.serial.fetch_add(1, std::memory_order_release);
	return got;
}

void WaveGraphSurroundPlayback::_set_parameter(const StringName &p_name, const Variant &p_value) {
	if (!voice || !wgapi.wg_voice_is_valid(voice)) {
		return;
	}
	const CharString name = String(p_name).utf8();
	const int32_t i = wgapi.wg_voice_find_input(voice, name.get_data());
	if (i < 0) {
		return;
	}
	const int32_t type = wgapi.wg_voice_input_type(voice, i);
	const double v = (p_value.get_type() == Variant::BOOL || type == WG_INPUT_TRIGGER || type == WG_INPUT_BOOL) ? (bool(p_value) ? 1.0 : 0.0) : double(p_value);
	wgapi.wg_voice_set_input(voice, i, v);
}

Variant WaveGraphSurroundPlayback::_get_parameter(const StringName &p_name) const {
	if (!voice || !wgapi.wg_voice_is_valid(voice)) {
		return Variant();
	}
	const CharString name = String(p_name).utf8();
	const int32_t i = wgapi.wg_voice_find_input(voice, name.get_data());
	return i < 0 ? Variant() : Variant(wgapi.wg_voice_get_input(voice, i));
}

// ---------------------------------------------------------------------------
// Stream

void WaveGraphSurround::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_graph", "graph"), &WaveGraphSurround::set_graph);
	ClassDB::bind_method(D_METHOD("get_graph"), &WaveGraphSurround::get_graph);
	ClassDB::bind_method(D_METHOD("set_pan_mode", "mode"), &WaveGraphSurround::set_pan_mode);
	ClassDB::bind_method(D_METHOD("get_pan_mode"), &WaveGraphSurround::get_pan_mode);
	ClassDB::bind_method(D_METHOD("set_azimuth", "degrees"), &WaveGraphSurround::set_azimuth);
	ClassDB::bind_method(D_METHOD("get_azimuth"), &WaveGraphSurround::get_azimuth);
	ClassDB::bind_method(D_METHOD("set_elevation", "degrees"), &WaveGraphSurround::set_elevation);
	ClassDB::bind_method(D_METHOD("get_elevation"), &WaveGraphSurround::get_elevation);
	ClassDB::bind_method(D_METHOD("set_width", "degrees"), &WaveGraphSurround::set_width);
	ClassDB::bind_method(D_METHOD("get_width"), &WaveGraphSurround::get_width);
	ClassDB::bind_method(D_METHOD("set_spread", "spread"), &WaveGraphSurround::set_spread);
	ClassDB::bind_method(D_METHOD("get_spread"), &WaveGraphSurround::get_spread);
	ClassDB::bind_method(D_METHOD("set_lfe", "send"), &WaveGraphSurround::set_lfe);
	ClassDB::bind_method(D_METHOD("get_lfe"), &WaveGraphSurround::get_lfe);
	ClassDB::bind_method(D_METHOD("set_feed", "feed"), &WaveGraphSurround::set_feed);
	ClassDB::bind_method(D_METHOD("get_feed"), &WaveGraphSurround::get_feed);
	ClassDB::bind_method(D_METHOD("set_force_layout", "layout"), &WaveGraphSurround::set_force_layout);
	ClassDB::bind_method(D_METHOD("get_force_layout"), &WaveGraphSurround::get_force_layout);
	ClassDB::bind_static_method("WaveGraphSurround", D_METHOD("output_layout"), &WaveGraphSurround::output_layout);
	ClassDB::bind_static_method("WaveGraphSurround", D_METHOD("selftest", "graph", "layout", "frames"), &WaveGraphSurround::selftest);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "graph", PROPERTY_HINT_RESOURCE_TYPE, "WaveGraph"), "set_graph", "get_graph");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "pan_mode", PROPERTY_HINT_ENUM, "Bed,Position"), "set_pan_mode", "get_pan_mode");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "azimuth", PROPERTY_HINT_RANGE, "-180,180,0.1,degrees"), "set_azimuth", "get_azimuth");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "elevation", PROPERTY_HINT_RANGE, "-90,90,0.1,degrees"), "set_elevation", "get_elevation");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "width", PROPERTY_HINT_RANGE, "0,360,0.1,degrees"), "set_width", "get_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "spread", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_spread", "get_spread");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lfe", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_lfe", "get_lfe");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "feed", PROPERTY_HINT_RANGE, "0,3"), "set_feed", "get_feed");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "force_layout", PROPERTY_HINT_ENUM, "Stereo,5.1,7.1,7.1.4"), "set_force_layout", "get_force_layout");

	BIND_ENUM_CONSTANT(PAN_BED);
	BIND_ENUM_CONSTANT(PAN_POSITION);
}

void WaveGraphSurround::set_graph(const Ref<WaveGraph> &p_graph) {
	graph = p_graph;
	emit_changed();
}

Ref<WaveGraph> WaveGraphSurround::get_graph() const {
	return graph;
}

void WaveGraphSurround::set_pan_mode(PanMode p_mode) {
	pan_mode.store(p_mode == PAN_POSITION ? WG_PAN_POSITION : WG_PAN_BED);
}

WaveGraphSurround::PanMode WaveGraphSurround::get_pan_mode() const {
	return pan_mode.load() == WG_PAN_POSITION ? PAN_POSITION : PAN_BED;
}

void WaveGraphSurround::set_azimuth(float p_degrees) {
	azimuth.store(p_degrees);
}

float WaveGraphSurround::get_azimuth() const {
	return azimuth.load();
}

void WaveGraphSurround::set_elevation(float p_degrees) {
	elevation.store(p_degrees);
}

float WaveGraphSurround::get_elevation() const {
	return elevation.load();
}

void WaveGraphSurround::set_width(float p_degrees) {
	width.store(p_degrees);
}

float WaveGraphSurround::get_width() const {
	return width.load();
}

void WaveGraphSurround::set_spread(float p_spread) {
	spread.store(p_spread);
}

float WaveGraphSurround::get_spread() const {
	return spread.load();
}

void WaveGraphSurround::set_lfe(float p_send) {
	lfe.store(p_send);
}

float WaveGraphSurround::get_lfe() const {
	return lfe.load();
}

void WaveGraphSurround::set_feed(int32_t p_feed) {
	feed = std::clamp(p_feed, 0, FEEDS - 1);
}

int32_t WaveGraphSurround::get_feed() const {
	return feed;
}

void WaveGraphSurround::set_force_layout(int32_t p_layout) {
	force_layout = p_layout >= 0 && p_layout < WG_LAYOUT_COUNT ? p_layout : -1;
}

int32_t WaveGraphSurround::get_force_layout() const {
	return force_layout;
}

wg_pan WaveGraphSurround::pan() const {
	wg_pan p = {};
	p.struct_size = sizeof(wg_pan);
	p.mode = pan_mode.load(std::memory_order_relaxed);
	p.azimuth = azimuth.load(std::memory_order_relaxed);
	p.elevation = elevation.load(std::memory_order_relaxed);
	p.width = width.load(std::memory_order_relaxed);
	p.spread = spread.load(std::memory_order_relaxed);
	p.lfe = lfe.load(std::memory_order_relaxed);
	return p;
}

int32_t WaveGraphSurround::output_layout() {
	AudioServer *as = AudioServer::get_singleton();
	if (!as) {
		return WG_LAYOUT_STEREO;
	}
	switch (as->get_speaker_mode()) {
		case AudioServer::SPEAKER_SURROUND_51:
			return WG_LAYOUT_5_1;
		case AudioServer::SPEAKER_SURROUND_71:
			return WG_LAYOUT_7_1;
		default:
			return WG_LAYOUT_STEREO;
	}
}

Ref<AudioStreamPlayback> WaveGraphSurround::_instantiate_playback() const {
	Ref<WaveGraphSurroundPlayback> playback;
	playback.instantiate();
	playback->stream = Ref<WaveGraphSurround>(const_cast<WaveGraphSurround *>(this));
	if (graph.is_valid() && graph->get_handle()) {
		wgb::sync_mix_rate();
		playback->graph = graph;
		playback->voice = wgapi.wg_voice_create(graph->get_handle());
	}
	return playback;
}

String WaveGraphSurround::_get_stream_name() const {
	return graph.is_valid() ? graph->_get_stream_name() : String("WaveGraphSurround");
}

double WaveGraphSurround::_get_length() const {
	return 0.0;
}

bool WaveGraphSurround::_is_monophonic() const {
	return false;
}

TypedArray<Dictionary> WaveGraphSurround::_get_parameter_list() const {
	return graph.is_valid() ? graph->_get_parameter_list() : TypedArray<Dictionary>();
}

Dictionary WaveGraphSurround::selftest(const Ref<WaveGraph> &p_graph, int32_t p_layout, int32_t p_frames) {
	Dictionary r;
	r["ok"] = false;
	const int32_t n = wgapi.wg_layout_channels(p_layout);
	if (p_graph.is_null() || !p_graph->get_handle() || n <= 2 || p_frames <= 0 || p_frames > FEED_FRAMES) {
		r["error"] = "needs a playable graph, a multichannel layout and 1..4096 frames";
		return r;
	}
	const int32_t pairs = n / 2;
	Ref<WaveGraphSurround> s;
	s.instantiate();
	s->set_graph(p_graph);
	s->set_force_layout(p_layout);
	s->set_feed(FEEDS - 1);
	s->set_pan_mode(PAN_POSITION);
	s->set_azimuth(70.0f);
	s->set_elevation(20.0f);
	s->set_width(40.0f);
	Ref<WaveGraphSurroundPlayback> pb = s->_instantiate_playback();
	pb->_start(0.0);
	std::vector<AudioFrame> front(static_cast<size_t>(p_frames));
	pb->_mix(front.data(), 1.0f, p_frames);
	// The bus: Godot copies the player's frames into every pair (SURROUND
	// target), then runs the effect once per pair, in order.
	Ref<AudioEffectWaveGraphSurround> fx;
	fx.instantiate();
	fx->set_feed(FEEDS - 1);
	fx->set_channel_pairs(pairs);
	std::vector<std::vector<AudioFrame>> bus(static_cast<size_t>(pairs), std::vector<AudioFrame>(static_cast<size_t>(p_frames)));
	for (int32_t p = 0; p < pairs; p++) {
		Ref<AudioEffectInstance> inst = fx->_instantiate();
		inst->_process(front.data(), bus[size_t(p)].data(), p_frames);
	}
	// A second read of the same step's feed is stale: silence.
	Ref<AudioEffectInstance> late = fx->_instantiate();
	late = fx->_instantiate(); // pair 1
	std::vector<AudioFrame> stale(static_cast<size_t>(p_frames));
	late->_process(front.data(), stale.data(), p_frames);
	float stale_peak = 0.0f;
	for (const AudioFrame &f : stale) {
		stale_peak = std::max(stale_peak, std::max(std::fabs(f.left), std::fabs(f.right)));
	}
	// The reference: the runtime's multichannel mix of a fresh voice.
	wg_voice *ref = wgapi.wg_voice_create(p_graph->get_handle());
	wgapi.wg_voice_start(ref);
	std::vector<float> want(static_cast<size_t>(p_frames) * static_cast<size_t>(n));
	wg_pan_state st = {};
	const wg_pan pan = s->pan();
	wgapi.wg_voice_mix_multi(ref, want.data(), p_frames, 1.0f, p_layout, &pan, &st);
	wgapi.wg_voice_destroy(ref);
	double max_err = 0.0;
	PackedFloat32Array energy;
	energy.resize(n);
	for (int32_t c = 0; c < n; c++) {
		double e = 0.0;
		for (int32_t i = 0; i < p_frames; i++) {
			const AudioFrame &got = bus[size_t(c / 2)][size_t(i)];
			const float v = (c & 1) ? got.right : got.left;
			max_err = std::max(max_err, double(std::fabs(v - want[size_t(i) * size_t(n) + size_t(c)])));
			e += double(v) * double(v);
		}
		energy[c] = float(e);
	}
	pb->_stop();
	r["ok"] = max_err == 0.0 && stale_peak == 0.0f;
	r["max_error"] = max_err;
	r["stale_peak"] = stale_peak;
	r["channels"] = n;
	r["pairs"] = pairs;
	r["energy"] = energy;
	return r;
}

// ---------------------------------------------------------------------------
// Bus effect

void AudioEffectWaveGraphSurroundInstance::_process(const void *p_src_buffer, AudioFrame *r_dst_buffer, int32_t p_frame_count) {
	const AudioFrame *src = static_cast<const AudioFrame *>(p_src_buffer);
	if (pair == 0) {
		std::memmove(r_dst_buffer, src, sizeof(AudioFrame) * size_t(std::max(p_frame_count, 0)));
		return;
	}
	Feed &f = feed_at(feed);
	const uint32_t serial = f.serial.load(std::memory_order_acquire);
	const int32_t n = f.channels.load(std::memory_order_relaxed);
	const int32_t frames = f.frames.load(std::memory_order_relaxed);
	const bool fresh = serial != f.consumed.load(std::memory_order_relaxed);
	if (!fresh || frames != p_frame_count || n < pair * 2 + 2) {
		// Nothing new this step (the stream stopped, or plays stereo).
		std::memset(static_cast<void *>(r_dst_buffer), 0, sizeof(AudioFrame) * size_t(std::max(p_frame_count, 0)));
	} else {
		for (int32_t i = 0; i < p_frame_count; i++) {
			r_dst_buffer[i].left = f.data[size_t(i) * size_t(n) + size_t(pair) * 2];
			r_dst_buffer[i].right = f.data[size_t(i) * size_t(n) + size_t(pair) * 2 + 1];
		}
	}
	if (pair == pairs - 1) {
		f.consumed.store(serial, std::memory_order_relaxed); // the step is read
	}
}

void AudioEffectWaveGraphSurround::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_feed", "feed"), &AudioEffectWaveGraphSurround::set_feed);
	ClassDB::bind_method(D_METHOD("get_feed"), &AudioEffectWaveGraphSurround::get_feed);
	ClassDB::bind_method(D_METHOD("set_channel_pairs", "pairs"), &AudioEffectWaveGraphSurround::set_channel_pairs);
	ClassDB::bind_method(D_METHOD("get_channel_pairs"), &AudioEffectWaveGraphSurround::get_channel_pairs);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "feed", PROPERTY_HINT_RANGE, "0,3"), "set_feed", "get_feed");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "channel_pairs", PROPERTY_HINT_RANGE, "0,6"), "set_channel_pairs", "get_channel_pairs");
}

void AudioEffectWaveGraphSurround::set_feed(int32_t p_feed) {
	feed = std::clamp(p_feed, 0, FEEDS - 1);
}

int32_t AudioEffectWaveGraphSurround::get_feed() const {
	return feed;
}

void AudioEffectWaveGraphSurround::set_channel_pairs(int32_t p_pairs) {
	channel_pairs = std::clamp(p_pairs, 0, WG_MAX_CHANNELS / 2);
	next = 0;
}

int32_t AudioEffectWaveGraphSurround::get_channel_pairs() const {
	return channel_pairs;
}

Ref<AudioEffectInstance> AudioEffectWaveGraphSurround::_instantiate() {
	// Godot instantiates an effect once per channel pair of the bus, in pair
	// order, every time the bus's effects change: counting gives each
	// instance its pair.
	int32_t pairs = channel_pairs;
	if (pairs <= 0) {
		AudioServer *as = AudioServer::get_singleton();
		pairs = as ? int32_t(as->get_speaker_mode()) + 1 : 1;
	}
	Ref<AudioEffectWaveGraphSurroundInstance> inst;
	inst.instantiate();
	inst->feed = feed;
	inst->pairs = pairs;
	inst->pair = int32_t(next % uint32_t(pairs));
	next++;
	return inst;
}
