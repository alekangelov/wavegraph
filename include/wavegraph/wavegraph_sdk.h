/* WaveGraph node SDK: add node types to WaveGraph from another GDExtension.
 * SPDX-License-Identifier: Apache-2.0
 *
 * A node pack is a GDExtension that registers an Engine singleton whose name
 * starts with "WaveGraphPack" and that has a method
 *
 *     int get_wavegraph_pack()
 *
 * returning the address of a static WGPack (below). WaveGraph reads every such
 * singleton the first time it needs its node catalog, after all extensions
 * have loaded. Packs are plain C structs and function pointers, so a pack can
 * be built with any compiler and shipped closed-source.
 *
 * Real-time rules for process(), on_trigger() and is_active(): no allocation,
 * no locks, no file access, no logging. Allocate in init().
 */
#ifndef WAVEGRAPH_SDK_H
#define WAVEGRAPH_SDK_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WG_SDK_ABI_VERSION 1
#define WG_MAX_BLOCK 256 /* process() never gets more frames than this */

/* Pin types (same order as WaveGraph's). */
enum {
	WG_PIN_TRIGGER = 0,
	WG_PIN_AUDIO = 1,
	WG_PIN_FLOAT = 2,
	WG_PIN_ENUM = 3,
	WG_PIN_BOOL = 4,
	WG_PIN_CLIP = 5,
};

typedef struct WGPin {
	const char *id; /* stable: saved in .wavegraph files */
	const char *label;
	int32_t type; /* WG_PIN_* */
	const char *unit; /* "", "hz", "ms", "db", "semitones", "0-1", "linear", "q", "pan" */
	float def, min, max;
} WGPin;

typedef struct WGContext WGContext; /* opaque: one node in one voice */
typedef struct WGInit WGInit; /* opaque: a node being prepared */

/* Prepared audio: interleaved stereo floats at the mix rate. */
typedef struct WGClip {
	const float *samples;
	int64_t frames;
	double mix_rate;
} WGClip;

/* Functions WaveGraph gives a pack. */
typedef struct WGHost {
	uint32_t abi_version;
	/* --- init (main thread) --- */
	double (*init_mix_rate)(const WGInit *init);
	double (*init_property_number)(const WGInit *init, const char *key, double fallback);
	/* Copies a text property into buf (NUL-terminated); returns its full length. */
	int32_t (*init_property_text)(const WGInit *init, const char *key, char *buf, int32_t buf_size);
	/* A clip named by one of the node's clip_properties (index into that list). */
	int32_t (*init_property_clip)(const WGInit *init, int32_t clip_property, WGClip *out);
	/* --- processing (audio thread) --- */
	double (*mix_rate)(const WGContext *ctx);
	float (*rate_scale)(const WGContext *ctx); /* the player's pitch scale */
	float (*value_in)(const WGContext *ctx, int32_t pin);
	/* Audio input or NULL when unconnected; *live = frames carrying signal. */
	const float *(*audio_in)(const WGContext *ctx, int32_t pin, int32_t *live);
	float *(*audio_out)(WGContext *ctx, int32_t pin);
	void (*set_audio_live)(WGContext *ctx, int32_t pin, int32_t live_frames);
	void (*set_value_out)(WGContext *ctx, int32_t pin, float value);
	/* A clip arriving on a Clip input (0 when none). */
	int32_t (*clip_in)(const WGContext *ctx, int32_t pin, WGClip *out);
	/* Fires a trigger output after delay_frames (0: now). Returns 0 if the queue is full. */
	int32_t (*fire)(WGContext *ctx, int32_t pin, int64_t delay_frames);
	/* Deterministic per-voice random number in [0, 1), seeded by the graph's seed. */
	double (*random)(WGContext *ctx);
} WGHost;

/* One node type. State is a block of state_size bytes per voice, zeroed
 * before init(). */
typedef struct WGNode {
	const char *id; /* unique across all packs: prefix it, e.g. "pro_convolver" */
	const char *title;
	const char *category; /* "Source", "Synth", "Control", "Event", "Mix", "Effect" */
	const char *description;
	const WGPin *inputs;
	int32_t input_count;
	const WGPin *outputs;
	int32_t output_count;
	/* Default node properties as JSON (an object), or NULL. */
	const char *default_properties_json;
	/* Property keys holding res:// paths of clips the node needs prepared
	 * before playback (an impulse response, a grain source), or NULL. */
	const char *const *clip_properties;
	int32_t clip_property_count;
	size_t state_size;
	void (*init)(void *state, const WGHost *host, const WGInit *init); /* main thread: allocate here */
	void (*destroy)(void *state); /* main thread: free what init allocated */
	void (*reset)(void *state); /* a voice (re)starts: no allocation */
	void (*on_trigger)(void *state, const WGHost *host, WGContext *ctx, int32_t pin);
	void (*process)(void *state, const WGHost *host, WGContext *ctx, int32_t frames);
	int32_t (*is_active)(const void *state); /* still producing sound or events */
	int32_t (*has_tail)(const void *state); /* still ringing out */
} WGNode;

typedef struct WGPack {
	uint32_t abi_version; /* WG_SDK_ABI_VERSION */
	const char *name; /* shown in the editor, e.g. "WaveGraph Pro" */
	const char *version;
	const WGNode *nodes;
	int32_t node_count;
} WGPack;

/* --- Packs outside Godot ------------------------------------------------
 * WaveGraph Studio, wgtool and other engines load a pack's shared library
 * directly (no Godot, no godot-cpp). They look for one exported C function,
 *
 *     WG_PACK_EXPORT const WGPack *wavegraph_pack(void);
 *
 * (or the "entry" a pack's wavegraph_pack.json manifest names), which returns
 * the same static WGPack the Godot singleton hands out. One library can carry
 * both: this export and the GDExtension entry point (see the SDK sample pack). */
#define WG_PACK_ENTRY_SYMBOL "wavegraph_pack"
typedef const WGPack *(*WGPackEntryFn)(void);
#if defined(_WIN32)
#define WG_PACK_EXPORT __declspec(dllexport)
#else
#define WG_PACK_EXPORT __attribute__((visibility("default")))
#endif
/* The pack manifest (wavegraph_pack.json) format this SDK describes. */
#define WG_PACK_MANIFEST_FORMAT 1

#ifdef __cplusplus
}
#endif

#endif /* WAVEGRAPH_SDK_H */
