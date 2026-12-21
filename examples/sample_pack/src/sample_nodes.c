/* WaveGraph SDK sample pack: two nodes written against wavegraph_sdk.h only.
 * SPDX-License-Identifier: Apache-2.0
 *
 *   sample_chirp     Source  a sine sweep on Play (start -> end Hz over Length,
 *                            a decaying envelope, a seeded random detune), Done
 *                            fires on the exact frame it ends
 *   sample_bitcrush  Effect  bit depth and sample-rate reduction with a dry/wet mix
 *
 * The library exports wavegraph_pack() for hosts without Godot (WaveGraph
 * Studio, wgtool, other engines). godot_entry.c adds the GDExtension entry
 * point to the same library, so one binary per platform serves everything.
 *
 * Rules (docs/sdk.md): process() and on_trigger() never allocate, lock, log
 * or touch files. Everything here is deterministic: same seed, same samples.
 */

#include "wavegraph_sdk.h"

#include <math.h>
#include <string.h>

#define SAMPLE_PI 3.14159265358979323846

/* --- Chirp ------------------------------------------------------------------ */

enum { CHIRP_IN_PLAY, CHIRP_IN_START, CHIRP_IN_END, CHIRP_IN_LENGTH, CHIRP_IN_LEVEL, CHIRP_IN_DETUNE };
enum { CHIRP_OUT_AUDIO, CHIRP_OUT_DONE };

static const WGPin chirp_inputs[] = {
	{ "play", "Play", WG_PIN_TRIGGER, "", 0.0f, 0.0f, 0.0f },
	{ "start", "Start", WG_PIN_FLOAT, "hz", 1200.0f, 20.0f, 20000.0f },
	{ "end", "End", WG_PIN_FLOAT, "hz", 180.0f, 20.0f, 20000.0f },
	{ "length", "Length", WG_PIN_FLOAT, "ms", 400.0f, 5.0f, 5000.0f },
	{ "level", "Level", WG_PIN_FLOAT, "linear", 0.5f, 0.0f, 1.0f },
	{ "detune", "Detune", WG_PIN_FLOAT, "0-1", 0.05f, 0.0f, 0.5f },
};
static const WGPin chirp_outputs[] = {
	{ "audio", "Audio", WG_PIN_AUDIO, "", 0.0f, 0.0f, 0.0f },
	{ "done", "Done", WG_PIN_TRIGGER, "", 0.0f, 0.0f, 0.0f },
};

typedef struct ChirpState {
	double phase; /* 0..1 */
	double freq; /* Hz now */
	double ratio; /* per-frame frequency factor */
	double level;
	int64_t at; /* frames played */
	int64_t total; /* frames to play */
	int32_t playing;
} ChirpState;

static void chirp_reset(void *p_state) {
	memset(p_state, 0, sizeof(ChirpState));
}

static void chirp_trigger(void *p_state, const WGHost *p_host, WGContext *p_ctx, int32_t p_pin) {
	ChirpState *s = (ChirpState *)p_state;
	if (p_pin != CHIRP_IN_PLAY) {
		return;
	}
	const double rate = p_host->mix_rate(p_ctx);
	const double spread = p_host->value_in(p_ctx, CHIRP_IN_DETUNE);
	/* A seeded random detune: the same seed plays the same chirp. */
	const double detune = 1.0 + spread * (p_host->random(p_ctx) * 2.0 - 1.0);
	const double f0 = p_host->value_in(p_ctx, CHIRP_IN_START) * detune;
	const double f1 = p_host->value_in(p_ctx, CHIRP_IN_END) * detune;
	s->total = (int64_t)(p_host->value_in(p_ctx, CHIRP_IN_LENGTH) * 0.001 * rate);
	if (s->total < 1) {
		s->total = 1;
	}
	s->freq = f0;
	s->ratio = pow(f1 / f0, 1.0 / (double)s->total);
	s->level = p_host->value_in(p_ctx, CHIRP_IN_LEVEL);
	s->phase = 0.0;
	s->at = 0;
	s->playing = 1;
}

static void chirp_process(void *p_state, const WGHost *p_host, WGContext *p_ctx, int32_t p_frames) {
	ChirpState *s = (ChirpState *)p_state;
	float *out = p_host->audio_out(p_ctx, CHIRP_OUT_AUDIO);
	const double rate = p_host->mix_rate(p_ctx);
	int32_t live = 0;
	for (int32_t i = 0; i < p_frames; i++) {
		float x = 0.0f;
		if (s->playing) {
			const double t = (double)s->at / (double)s->total;
			const double env = (1.0 - t) * (1.0 - t);
			x = (float)(sin(2.0 * SAMPLE_PI * s->phase) * env * s->level);
			s->phase += s->freq / rate;
			s->phase -= floor(s->phase);
			s->freq *= s->ratio;
			s->at++;
			live = i + 1;
			if (s->at >= s->total) {
				s->playing = 0;
				p_host->fire(p_ctx, CHIRP_OUT_DONE, i + 1); /* the frame after the last sample */
			}
		}
		if (out) {
			out[i * 2] = x;
			out[i * 2 + 1] = x;
		}
	}
	p_host->set_audio_live(p_ctx, CHIRP_OUT_AUDIO, live);
}

static int32_t chirp_is_active(const void *p_state) {
	return ((const ChirpState *)p_state)->playing;
}

/* --- Bitcrush --------------------------------------------------------------- */

enum { CRUSH_IN_AUDIO, CRUSH_IN_BITS, CRUSH_IN_DOWNSAMPLE, CRUSH_IN_MIX };

static const WGPin crush_inputs[] = {
	{ "audio", "Audio", WG_PIN_AUDIO, "", 0.0f, 0.0f, 0.0f },
	{ "bits", "Bits", WG_PIN_FLOAT, "", 6.0f, 1.0f, 16.0f },
	{ "downsample", "Downsample", WG_PIN_FLOAT, "", 4.0f, 1.0f, 64.0f },
	{ "mix", "Mix", WG_PIN_FLOAT, "0-1", 1.0f, 0.0f, 1.0f },
};
static const WGPin crush_outputs[] = {
	{ "audio", "Audio", WG_PIN_AUDIO, "", 0.0f, 0.0f, 0.0f },
};

typedef struct CrushState {
	float held[2];
	int32_t counter;
} CrushState;

static void crush_reset(void *p_state) {
	memset(p_state, 0, sizeof(CrushState));
}

static void crush_process(void *p_state, const WGHost *p_host, WGContext *p_ctx, int32_t p_frames) {
	CrushState *s = (CrushState *)p_state;
	int32_t live = 0;
	const float *in = p_host->audio_in(p_ctx, CRUSH_IN_AUDIO, &live);
	float *out = p_host->audio_out(p_ctx, 0);
	if (!out) {
		return;
	}
	if (!in) {
		live = 0;
	}
	int32_t bits = (int32_t)(p_host->value_in(p_ctx, CRUSH_IN_BITS) + 0.5f);
	bits = bits < 1 ? 1 : bits > 16 ? 16 : bits;
	int32_t hold = (int32_t)(p_host->value_in(p_ctx, CRUSH_IN_DOWNSAMPLE) + 0.5f);
	hold = hold < 1 ? 1 : hold > 64 ? 64 : hold;
	const float wet = p_host->value_in(p_ctx, CRUSH_IN_MIX);
	const float steps = (float)(1 << (bits - 1));
	for (int32_t i = 0; i < p_frames; i++) {
		if (i >= live) {
			out[i * 2] = 0.0f;
			out[i * 2 + 1] = 0.0f;
			continue;
		}
		if (s->counter == 0) {
			s->held[0] = floorf(in[i * 2] * steps + 0.5f) / steps;
			s->held[1] = floorf(in[i * 2 + 1] * steps + 0.5f) / steps;
		}
		s->counter = (s->counter + 1) % hold;
		out[i * 2] = s->held[0] * wet + in[i * 2] * (1.0f - wet);
		out[i * 2 + 1] = s->held[1] * wet + in[i * 2 + 1] * (1.0f - wet);
	}
	p_host->set_audio_live(p_ctx, 0, live);
}

/* --- The pack --------------------------------------------------------------- */

static const WGNode sample_nodes[] = {
	{
			"sample_chirp", "Chirp", "Source", "SDK sample: a sine sweep with a decaying envelope and a seeded random detune.",
			chirp_inputs, 6, chirp_outputs, 2,
			"{}", NULL, 0,
			sizeof(ChirpState),
			NULL, NULL, chirp_reset, chirp_trigger, chirp_process, chirp_is_active, NULL,
	},
	{
			"sample_bitcrush", "Bitcrush", "Effect", "SDK sample: fewer bits and a lower sample rate, mixed with the dry signal.",
			crush_inputs, 4, crush_outputs, 1,
			"{}", NULL, 0,
			sizeof(CrushState),
			NULL, NULL, crush_reset, NULL, crush_process, NULL, NULL,
	},
};

#ifndef SAMPLE_PACK_VERSION
#define SAMPLE_PACK_VERSION "1.0.0"
#endif

const WGPack sample_pack = { WG_SDK_ABI_VERSION, "WaveGraph SDK Sample", SAMPLE_PACK_VERSION, sample_nodes, 2 };

/* Hosts without Godot call this (WG_PACK_ENTRY_SYMBOL). */
WG_PACK_EXPORT const WGPack *wavegraph_pack(void) {
	return &sample_pack;
}
