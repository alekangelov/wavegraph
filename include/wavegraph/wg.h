/* SPDX-License-Identifier: Apache-2.0
 * WaveGraph runtime: the stable C API of the closed WaveGraph runtime library.
 * This header is public (it ships with the open-source Godot bridge); the
 * library behind it is closed source.
 *
 * The runtime (wavegraph_runtime.dll / libwavegraph_runtime.so / .dylib) holds
 * the whole engine: graph documents, the compiler, voices and node kernels,
 * node packs (sdk/wavegraph_sdk.h), interactive music, the voice registry and
 * the mix helpers. Engine integrations (the open-source Godot bridge, other
 * engines, tests) talk to it only through this header.
 *
 * ABI rules
 * - Plain C: opaque handles, fixed-width integers, double/float, UTF-8 text.
 *   No C++ types, no STL, nothing throws across this boundary.
 * - WG_API_VERSION changes whenever a function, struct or semantic changes in
 *   an incompatible way. wg_api_version() returns the version the library was
 *   built with; a host refuses a library whose version differs from the one it
 *   was compiled against. Structs passed in carry their size (struct_size) so
 *   fields can be appended compatibly.
 * - Strings returned by the runtime go into a wg_text the caller owns
 *   (wg_text_new / wg_text_free). Strings passed in are borrowed for the call.
 *
 * Threads
 * - Everything is main-thread only unless marked AUDIO THREAD. Functions
 *   marked AUDIO THREAD never allocate, lock, log or touch files.
 *
 * Structured calls
 * - The document and editing surface (add_node, get_inputs, music segments,
 *   catalog, ...) is reached through wg_*_call(object, method, args, result):
 *   args is a JSON array, result a JSON value, both in WaveGraph's typed JSON
 *   (docs: bridge/README.md "Typed JSON"): plain JSON for null, bools,
 *   strings, arrays and string-keyed objects; integers are numbers without a
 *   fraction or exponent, floats always have one; other values are
 *   single-key objects: {"$f":"nan"|"inf"|"-inf"}, {"$v2":[x,y]},
 *   {"$d":[k1,v1,k2,v2,...]} (a dictionary with non-string keys),
 *   {"$pi32":[...]}, {"$pi64":[...]}, {"$pf32":[...]}, {"$pf64":[...]},
 *   {"$ps":[...]}, {"$pv2":[x0,y0,x1,y1,...]}, {"$pb":[...]} (packed arrays).
 */
#ifndef WAVEGRAPH_WG_H
#define WAVEGRAPH_WG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WG_API_VERSION 1

#if defined(_WIN32)
#if defined(WG_RUNTIME_BUILD)
#define WG_API __declspec(dllexport)
#else
#define WG_API __declspec(dllimport)
#endif
#else
#define WG_API __attribute__((visibility("default")))
#endif

/* Result codes. */
enum {
	WG_OK = 0,
	WG_ERR_FAILED = 1,
	WG_ERR_INVALID = 2, /* a null handle or a bad argument */
	WG_ERR_UNKNOWN_METHOD = 3, /* wg_*_call: no such method */
	WG_ERR_PARSE = 4, /* wg_*_call: args aren't typed JSON */
	WG_ERR_NOT_FOUND = 5,
	WG_ERR_UNAVAILABLE = 6,
	WG_ERR_UNRECOGNIZED = 7, /* not a WaveGraph document */
};

/* Log levels for wg_host.log. */
enum {
	WG_LOG_INFO = 0,
	WG_LOG_WARNING = 1,
	WG_LOG_ERROR = 2,
};

/* Flags for wg_host.notify: what changed on an object (a graph or music). */
enum {
	WG_NOTIFY_CHANGED = 1, /* any saved state changed (Resource.changed) */
	WG_NOTIFY_STRUCTURE = 2, /* nodes, wires or inputs changed (needs a recompile) */
	WG_NOTIFY_PROPERTY_LIST = 4, /* the inputs list changed (parameter names) */
};

/* Graph input types (wg_voice_input_type). */
enum {
	WG_INPUT_TRIGGER = 0,
	WG_INPUT_FLOAT = 2,
	WG_INPUT_ENUM = 3,
	WG_INPUT_BOOL = 4,
};

typedef struct wg_runtime wg_runtime;
typedef struct wg_graph wg_graph; /* a graph document + its compiled program; refcounted */
typedef struct wg_voice wg_voice; /* one playing instance of a graph */
typedef struct wg_music wg_music; /* an interactive music document; refcounted */
typedef struct wg_music_voice wg_music_voice;
typedef struct wg_reference wg_reference; /* the fixed reference graph (tests) */
typedef struct wg_reference_voice wg_reference_voice;
typedef struct wg_clip wg_clip; /* decoded audio; refcounted, immutable */
typedef struct wg_text wg_text; /* a UTF-8 string the caller owns */

/* A node pack (sdk/wavegraph_sdk.h WGPack) the host found. */
typedef struct wg_pack_source {
	const char *name; /* e.g. the Godot singleton name "WaveGraphPackPro" */
	const void *pack; /* const WGPack *, or NULL when the source has none */
} wg_pack_source;

/* What the runtime needs from its host. Every callback is optional (NULL)
 * and called on the main thread only. */
typedef struct wg_host {
	uint32_t struct_size; /* sizeof(wg_host) */
	void *user;
	/* Errors and warnings (never called on the audio thread). */
	void (*log)(void *user, int32_t level, const char *message);
	/* A clip by path (res://..., uid://...). Return a new reference (the
	 * runtime releases it), or NULL with *r_missing = 1 when there is no such
	 * file, or NULL with an error text when it can't be decoded. */
	wg_clip *(*load_clip)(void *user, const char *path, double mix_rate, wg_text *r_error, int32_t *r_missing);
	/* uid:// resolved and the path simplified, for sub-graph references. */
	void (*canonical_path)(void *user, const char *path, wg_text *r_out);
	/* The graph loaded at a canonical path. cached_only: only one the host
	 * already has loaded (no file access). Returns a borrowed handle or NULL;
	 * *r_exists tells whether the file exists at all. */
	wg_graph *(*load_graph)(void *user, const char *canonical_path, int32_t cached_only, int32_t *r_exists);
	/* Saves graph (or, when graph is NULL, a new graph made from text) at
	 * path, so the host's loaders see it. Returns WG_OK. */
	int32_t (*save_graph)(void *user, wg_graph *graph, const char *path, const char *text);
	/* An object changed (flags: WG_NOTIFY_*). object_user is what the host
	 * gave wg_graph_create / wg_music_create. */
	void (*notify)(void *user, void *object_user, uint32_t flags);
	/* Node packs: fill up to max entries, return how many there are. */
	int32_t (*list_packs)(void *user, wg_pack_source *r_out, int32_t max);
	/* The first voice of a graph with Caption nodes started: poll captions. */
	void (*captions_needed)(void *user);
} wg_host;

/* ------------------------------------------------------------------------ */
/* Library */

/* WG_API_VERSION the library was built with. */
WG_API uint32_t wg_api_version(void);
/* "major.minor.patch" of the engine. */
WG_API const char *wg_version_string(void);
/* 1 in allocation-audit builds (counts allocations inside voice mixing). */
WG_API int32_t wg_audit_enabled(void);

/* Text the caller owns. */
WG_API wg_text *wg_text_new(void);
WG_API void wg_text_free(wg_text *text);
WG_API const char *wg_text_data(const wg_text *text); /* NUL-terminated */
WG_API size_t wg_text_size(const wg_text *text); /* bytes, without the NUL */
WG_API void wg_text_set(wg_text *text, const char *utf8, size_t size);

/* ------------------------------------------------------------------------ */
/* Runtime: one per process. */

WG_API wg_runtime *wg_runtime_create(const wg_host *host, double mix_rate);
WG_API void wg_runtime_destroy(wg_runtime *rt);
WG_API void wg_runtime_set_mix_rate(wg_runtime *rt, double mix_rate);
WG_API double wg_runtime_get_mix_rate(const wg_runtime *rt);
/* Process-wide calls (catalog, packs, clip helpers, mix registry, captions):
 * see docs in bridge/README.md. */
WG_API int32_t wg_runtime_call(wg_runtime *rt, const char *method, const char *args_json, wg_text *r_result);
/* Drops every decoded clip, so the next compile reads audio again. */
WG_API void wg_runtime_clear_clip_cache(wg_runtime *rt);

/* ------------------------------------------------------------------------ */
/* Clips: decoded audio the host hands the runtime. */

/* samples: interleaved stereo at mix_rate (already resampled), frames frames.
 * source_rate: the file's own rate. mono: 1 when the source was mono (both
 * channels equal). name: for diagnostics. The runtime copies the samples. */
WG_API wg_clip *wg_clip_create(const float *samples, int64_t frames, double mix_rate, double source_rate, int32_t mono, const char *name);
/* Same, from any channel count at the source rate: resampled to mix_rate. */
WG_API wg_clip *wg_clip_create_resampled(const float *samples, int64_t frames, int32_t channels, double source_rate, double mix_rate, const char *name, wg_text *r_error);
WG_API wg_clip *wg_clip_retain(wg_clip *clip);
WG_API void wg_clip_release(wg_clip *clip);
WG_API int64_t wg_clip_frames(const wg_clip *clip);

/* ------------------------------------------------------------------------ */
/* Graphs */

/* object_user is passed back in wg_host.notify. The handle starts with one
 * reference (the creator's). */
WG_API wg_graph *wg_graph_create(wg_runtime *rt, void *object_user);
WG_API wg_graph *wg_graph_retain(wg_graph *graph);
/* Drops a reference. The creator calls it when its object goes away; the
 * object_user is forgotten then (no more notifications). */
WG_API void wg_graph_release(wg_graph *graph);
WG_API void wg_graph_detach(wg_graph *graph); /* forget object_user, keep the graph */
/* The graph's resource path (diagnostics, sub-graph cycles, live recording). */
WG_API void wg_graph_set_path(wg_graph *graph, const char *path);
/* Loads .wavegraph text. WG_OK or WG_ERR_PARSE (logged). */
WG_API int32_t wg_graph_load_text(wg_graph *graph, const char *text);
WG_API void wg_graph_to_text(const wg_graph *graph, wg_text *r_text);
/* Compiles now. 1 when playable. Diagnostics: wg_graph_diagnostics. */
WG_API int32_t wg_graph_compile(wg_graph *graph);
WG_API void wg_graph_diagnostics(wg_graph *graph, wg_text *r_json);
/* The edit counter (bumped by every document change). */
WG_API uint64_t wg_graph_edits(const wg_graph *graph);
/* Everything else on a graph (document editing, inspection, mixing keys). */
WG_API int32_t wg_graph_call(wg_graph *graph, const char *method, const char *args_json, wg_text *r_result);
/* Opt-in inspection (wire activity, node costs, scope); costs a little CPU. */
WG_API void wg_graph_set_inspect(wg_graph *graph, int32_t enabled);
/* Renders one voice offline into out (interleaved stereo, room for
 * max_frames frames), the way a player would (512-frame callbacks).
 * inputs_json: {"name": value} set before the start; changes_json:
 * [{"frame": n, "input": name, "value": v}]. seed < 0: the graph's own
 * random state. Returns the frames written. */
WG_API int64_t wg_graph_render(wg_graph *graph, const char *inputs_json, const char *changes_json, int64_t max_frames, int64_t seed, float *out);
/* Fires a trigger input in every voice of this graph (by name). */
WG_API int32_t wg_graph_fire(wg_graph *graph, const char *input);

/* ------------------------------------------------------------------------ */
/* Voices */

/* Main thread: a voice of the graph's current program (compiles if needed).
 * Never NULL for a valid graph; a graph that can't play gives a silent voice
 * (wg_voice_is_valid() == 0). */
WG_API wg_voice *wg_voice_create(wg_graph *graph);
WG_API void wg_voice_destroy(wg_voice *voice);
WG_API int32_t wg_voice_is_valid(const wg_voice *voice);
/* Main thread: (re)starts the voice; claims a voice-registry slot. 0 when
 * the category refused it. */
WG_API int32_t wg_voice_start(wg_voice *voice);
WG_API void wg_voice_stop(wg_voice *voice);
WG_API int32_t wg_voice_is_playing(const wg_voice *voice);
WG_API double wg_voice_position(const wg_voice *voice); /* seconds */
/* AUDIO THREAD: renders up to frames stereo frames into out (interleaved
 * floats; the rest of the buffer is zeroed). Returns frames written; fewer
 * than asked means the voice ended. */
WG_API int32_t wg_voice_mix(wg_voice *voice, float *out, int32_t frames, float rate_scale);
/* Inputs, by index into the compiled program's inputs. */
WG_API int32_t wg_voice_input_count(const wg_voice *voice);
WG_API int32_t wg_voice_find_input(const wg_voice *voice, const char *name); /* -1: none */
WG_API int32_t wg_voice_input_type(const wg_voice *voice, int32_t index); /* WG_INPUT_* */
WG_API const char *wg_voice_input_name(const wg_voice *voice, int32_t index); /* valid while the voice lives */
/* Sets an input like parameters/<name> = value: floats are clamped, bools are
 * 0/1, a trigger fires when value != 0, on-play inputs only change before the
 * start. Any thread (lock-free). */
WG_API void wg_voice_set_input(wg_voice *voice, int32_t index, double value);
WG_API double wg_voice_get_input(const wg_voice *voice, int32_t index);
WG_API void wg_voice_fire(wg_voice *voice, int32_t index);
/* Mixing. */
WG_API void wg_voice_set_audibility(wg_voice *voice, float linear);
WG_API float wg_voice_get_audibility(const wg_voice *voice);
WG_API void wg_voice_set_listener_distance(wg_voice *voice, float distance);
WG_API float wg_voice_get_listener_distance(const wg_voice *voice);
WG_API int32_t wg_voice_is_virtual(const wg_voice *voice);
WG_API int32_t wg_voice_was_refused(const wg_voice *voice);
WG_API int32_t wg_voice_priority(const wg_voice *voice);
WG_API void wg_voice_category(const wg_voice *voice, wg_text *r_name);

/* ------------------------------------------------------------------------ */
/* Interactive music */

WG_API wg_music *wg_music_create(wg_runtime *rt, void *object_user);
WG_API wg_music *wg_music_retain(wg_music *music);
WG_API void wg_music_release(wg_music *music);
WG_API void wg_music_set_path(wg_music *music, const char *path);
/* Document editing, compile, runtime state (set_state, poll, ...). */
WG_API int32_t wg_music_call(wg_music *music, const char *method, const char *args_json, wg_text *r_result);
/* Offline render like the music's playback would (actions_json:
 * [{"frame": n, "state": name} | {"frame": n, "stinger": name} |
 * {"frame": n, "param": name, "value": v}]). Returns the frames written. */
WG_API int64_t wg_music_render(wg_music *music, int64_t frames, const char *actions_json, float *out);

WG_API wg_music_voice *wg_music_voice_create(wg_music *music);
WG_API void wg_music_voice_destroy(wg_music_voice *voice);
WG_API void wg_music_voice_start(wg_music_voice *voice);
WG_API void wg_music_voice_stop(wg_music_voice *voice);
WG_API int32_t wg_music_voice_is_playing(const wg_music_voice *voice);
WG_API double wg_music_voice_position(const wg_music_voice *voice); /* seconds */
/* AUDIO THREAD. Writes every frame; returns frames (0 when not playing). */
WG_API int32_t wg_music_voice_mix(wg_music_voice *voice, float *out, int32_t frames, float rate_scale);
/* Per-playback state and parameters (typed JSON results). */
WG_API int32_t wg_music_voice_call(wg_music_voice *voice, const char *method, const char *args_json, wg_text *r_result);

/* ------------------------------------------------------------------------ */
/* The fixed reference graph (phase-0 proof; tests compare graphs to it). */

WG_API wg_reference *wg_reference_create(wg_runtime *rt);
WG_API void wg_reference_release(wg_reference *ref);
/* Settings and inspection (typed JSON). */
WG_API int32_t wg_reference_call(wg_reference *ref, const char *method, const char *args_json, wg_text *r_result);
/* The clips of a surface (0 or 1), decoded at the runtime's mix rate; NULL
 * entries are clips that failed to decode (their errors in errors_json, an
 * array of strings). weights: NULL keeps the surface's current weights. */
WG_API void wg_reference_set_clips(wg_reference *ref, int32_t surface, wg_clip *const *clips, int32_t count, const float *weights, int32_t weight_count, const char *errors_json);
/* Renders one voice offline like wg_graph_render (no seed: the reference's
 * own random state). */
WG_API int64_t wg_reference_render(wg_reference *ref, const char *inputs_json, const char *changes_json, int64_t max_frames, float *out);
WG_API wg_reference_voice *wg_reference_voice_create(wg_reference *ref);
WG_API void wg_reference_voice_destroy(wg_reference_voice *voice);
WG_API void wg_reference_voice_start(wg_reference_voice *voice);
WG_API void wg_reference_voice_stop(wg_reference_voice *voice);
WG_API int32_t wg_reference_voice_is_playing(const wg_reference_voice *voice);
WG_API double wg_reference_voice_position(const wg_reference_voice *voice);
WG_API int32_t wg_reference_voice_mix(wg_reference_voice *voice, float *out, int32_t frames, float rate_scale); /* AUDIO THREAD */
WG_API void wg_reference_voice_set_input(wg_reference_voice *voice, const char *name, double value);
WG_API double wg_reference_voice_get_input(const wg_reference_voice *voice, const char *name);

/* ------------------------------------------------------------------------ */
/* Mixing helpers (main thread; the voice registry is in the runtime). */

typedef struct wg_duck_state {
	float current_db;
	float hold_left_ms;
	float trigger_db;
} wg_duck_state;

/* One snapshot's say over one bus (see wg_mix_blend_bus_level). */
typedef struct wg_snapshot_level {
	float weight;
	int32_t has_volume;
	float volume_db;
	int32_t has_mute;
	int32_t mute;
} wg_snapshot_level;

WG_API void wg_duck_init(wg_duck_state *state);
WG_API void wg_duck_update(wg_duck_state *state, float level_db, float threshold_db, float amount_db, float attack_ms, float release_ms, float hold_ms, float delta);
/* Moves every category's HDR gain; returns the window's top (dB). */
WG_API float wg_hdr_update(wg_runtime *rt, float window_db, float ratio, float release_db_per_second, float delta);
WG_API void wg_hdr_reset(wg_runtime *rt);
WG_API void wg_mix_blend_bus_level(float base_db, int32_t base_mute, const wg_snapshot_level *layers, int32_t count, int32_t has_duck, float duck_db, float *r_volume_db, int32_t *r_mute);
WG_API double wg_mix_blend_effect_parameter(int32_t is_frequency, double from, double to, double weight);
WG_API float wg_mix_lin_to_db(float linear);
WG_API float wg_mix_db_to_lin(float db);
WG_API float wg_mix_approach(float value, float target, float rate, float delta);

/* ------------------------------------------------------------------------ */
/* Captions (Caption nodes push them from the audio thread). */

typedef struct wg_caption {
	char text[200]; /* UTF-8 template, NUL-terminated */
	float value;
	float priority;
	float duration_ms;
	int32_t spatial;
	float distance;
	float azimuth;
	float elevation;
	float occlusion;
	int32_t room;
	int32_t source;
} wg_caption;

/* Takes the oldest caption; 0 when there is none. */
WG_API int32_t wg_caption_pop(wg_runtime *rt, wg_caption *r_caption);
WG_API uint64_t wg_caption_dropped_count(void);

/* ------------------------------------------------------------------------ */
/* Audit and callback timing (every voice/music/reference mix call). */

typedef struct wg_mix_stats {
	uint64_t calls;
	uint64_t frames;
	uint64_t ns_total;
	uint64_t ns_max;
	uint64_t allocations; /* audit builds */
} wg_mix_stats;

WG_API void wg_mix_stats_get(wg_mix_stats *r_stats);
WG_API void wg_mix_stats_reset(void);
/* Audit builds: makes every mix call allocate once (positive control). */
WG_API void wg_audit_force_allocation(int32_t enabled);
/* Audit builds: a host that wraps wg_*_mix in its own audio callback
 * reports its own allocations here (AUDIO THREAD; counts only while a mix
 * scope is open on this thread, see wg_audit_scope_*). */
WG_API void wg_audit_note_allocation(void);
WG_API void wg_audit_scope_begin(void);
WG_API void wg_audit_scope_end(void);
WG_API int32_t wg_audit_scope_active(void);

/* ------------------------------------------------------------------------ */
/* Banks, streaming and memory (closed runtime docs: core/docs/streaming.md)
 *
 * A bank (.wgbank, built offline with `wgtool bank build`) holds compiled
 * graphs and their clips for one platform and mix rate. Loading one needs no
 * document parser or compiler. Graphs from a bank play like any graph
 * (wg_voice_*); they have no document, so editing calls change nothing.
 * Clips can be decoded, compressed in memory (PCM16, ADPCM) or streamed by
 * the runtime's I/O thread with a resident head; the audio thread never
 * waits for a stream (a late block plays as silence and counts as a
 * starvation). These functions are additions to API version 1. */

typedef struct wg_bank wg_bank; /* a loaded bank; its graphs keep what they use alive */

/* Memory categories (wg_memory_stats.bytes and .budget, wg_memory_set_budget). */
enum {
	WG_MEM_DECODED = 0, /* float clips */
	WG_MEM_COMPRESSED = 1, /* PCM16 / ADPCM clips in memory */
	WG_MEM_STREAM_RESIDENT = 2, /* resident heads of streamed clips */
	WG_MEM_STREAM_BUFFERS = 3, /* stream ring buffers */
	WG_MEM_READERS = 4, /* per-voice decode scratch */
	WG_MEM_BANK = 5, /* bank programs and tables */
	WG_MEM_COUNT = 6,
};

typedef struct wg_memory_stats {
	uint32_t struct_size; /* sizeof(wg_memory_stats), set by the caller */
	int64_t bytes[WG_MEM_COUNT];
	int64_t budget[WG_MEM_COUNT]; /* 0: none */
	int32_t streams_active;
	int32_t streams_max;
	uint64_t streams_started;
	uint64_t stream_refusals; /* no free stream: the clip played its resident head only */
	uint64_t starvations; /* blocks that arrived late (played as silence) */
	uint64_t blocks_read; /* by the I/O thread */
	uint64_t bytes_read;
	uint64_t blocks_decoded; /* by voices */
	uint64_t decode_ns; /* decode time, while timing is on (wg_runtime_call "memory_timing") */
} wg_memory_stats;

/* Loads a bank built for the runtime's mix rate. NULL with an error text on
 * failure (missing, damaged, other rate, over a memory budget). */
WG_API wg_bank *wg_bank_load(wg_runtime *rt, const char *path, wg_text *r_error);
WG_API void wg_bank_release(wg_bank *bank);
WG_API int32_t wg_bank_graph_count(const wg_bank *bank);
WG_API void wg_bank_graph_name(const wg_bank *bank, int32_t index, wg_text *r_name); /* res:// path */
/* A new graph handle (release with wg_graph_release) for the bank's graph
 * named name (its res:// path), or NULL. */
WG_API wg_graph *wg_bank_graph(wg_bank *bank, const char *name, void *object_user);
/* Any thread. */
WG_API void wg_memory_stats_get(wg_memory_stats *r_stats);
WG_API void wg_memory_stats_reset(void); /* the counters, not the bytes */
/* Budgets are checked when clips and banks load, never while mixing. 0: none. */
WG_API void wg_memory_set_budget(int32_t category, int64_t bytes);
/* Simultaneous streams and ring depth per stream (blocks of 256 frames).
 * WG_ERR_UNAVAILABLE while any stream plays. */
WG_API int32_t wg_stream_configure(int32_t max_streams, int32_t ring_blocks);
/* Stops the I/O thread; a host calls it before unloading the library. */
WG_API void wg_stream_shutdown(void);

/* ------------------------------------------------------------------------ */
/* Every exported function, for hosts that load the library at run time:
 *   #define X(ret, name, args) ret (*name) args;
 *   struct { WG_API_FUNCTIONS(X) } api;
 * and resolve each name with GetProcAddress / dlsym. */
#define WG_API_FUNCTIONS(X) \
	X(uint32_t, wg_api_version, (void)) \
	X(const char *, wg_version_string, (void)) \
	X(int32_t, wg_audit_enabled, (void)) \
	X(wg_text *, wg_text_new, (void)) \
	X(void, wg_text_free, (wg_text *)) \
	X(const char *, wg_text_data, (const wg_text *)) \
	X(size_t, wg_text_size, (const wg_text *)) \
	X(void, wg_text_set, (wg_text *, const char *, size_t)) \
	X(wg_runtime *, wg_runtime_create, (const wg_host *, double)) \
	X(void, wg_runtime_destroy, (wg_runtime *)) \
	X(void, wg_runtime_set_mix_rate, (wg_runtime *, double)) \
	X(double, wg_runtime_get_mix_rate, (const wg_runtime *)) \
	X(int32_t, wg_runtime_call, (wg_runtime *, const char *, const char *, wg_text *)) \
	X(void, wg_runtime_clear_clip_cache, (wg_runtime *)) \
	X(wg_clip *, wg_clip_create, (const float *, int64_t, double, double, int32_t, const char *)) \
	X(wg_clip *, wg_clip_create_resampled, (const float *, int64_t, int32_t, double, double, const char *, wg_text *)) \
	X(wg_clip *, wg_clip_retain, (wg_clip *)) \
	X(void, wg_clip_release, (wg_clip *)) \
	X(int64_t, wg_clip_frames, (const wg_clip *)) \
	X(wg_graph *, wg_graph_create, (wg_runtime *, void *)) \
	X(wg_graph *, wg_graph_retain, (wg_graph *)) \
	X(void, wg_graph_release, (wg_graph *)) \
	X(void, wg_graph_detach, (wg_graph *)) \
	X(void, wg_graph_set_path, (wg_graph *, const char *)) \
	X(int32_t, wg_graph_load_text, (wg_graph *, const char *)) \
	X(void, wg_graph_to_text, (const wg_graph *, wg_text *)) \
	X(int32_t, wg_graph_compile, (wg_graph *)) \
	X(void, wg_graph_diagnostics, (wg_graph *, wg_text *)) \
	X(uint64_t, wg_graph_edits, (const wg_graph *)) \
	X(int32_t, wg_graph_call, (wg_graph *, const char *, const char *, wg_text *)) \
	X(void, wg_graph_set_inspect, (wg_graph *, int32_t)) \
	X(int64_t, wg_graph_render, (wg_graph *, const char *, const char *, int64_t, int64_t, float *)) \
	X(int32_t, wg_graph_fire, (wg_graph *, const char *)) \
	X(wg_voice *, wg_voice_create, (wg_graph *)) \
	X(void, wg_voice_destroy, (wg_voice *)) \
	X(int32_t, wg_voice_is_valid, (const wg_voice *)) \
	X(int32_t, wg_voice_start, (wg_voice *)) \
	X(void, wg_voice_stop, (wg_voice *)) \
	X(int32_t, wg_voice_is_playing, (const wg_voice *)) \
	X(double, wg_voice_position, (const wg_voice *)) \
	X(int32_t, wg_voice_mix, (wg_voice *, float *, int32_t, float)) \
	X(int32_t, wg_voice_input_count, (const wg_voice *)) \
	X(int32_t, wg_voice_find_input, (const wg_voice *, const char *)) \
	X(int32_t, wg_voice_input_type, (const wg_voice *, int32_t)) \
	X(const char *, wg_voice_input_name, (const wg_voice *, int32_t)) \
	X(void, wg_voice_set_input, (wg_voice *, int32_t, double)) \
	X(double, wg_voice_get_input, (const wg_voice *, int32_t)) \
	X(void, wg_voice_fire, (wg_voice *, int32_t)) \
	X(void, wg_voice_set_audibility, (wg_voice *, float)) \
	X(float, wg_voice_get_audibility, (const wg_voice *)) \
	X(void, wg_voice_set_listener_distance, (wg_voice *, float)) \
	X(float, wg_voice_get_listener_distance, (const wg_voice *)) \
	X(int32_t, wg_voice_is_virtual, (const wg_voice *)) \
	X(int32_t, wg_voice_was_refused, (const wg_voice *)) \
	X(int32_t, wg_voice_priority, (const wg_voice *)) \
	X(void, wg_voice_category, (const wg_voice *, wg_text *)) \
	X(wg_music *, wg_music_create, (wg_runtime *, void *)) \
	X(wg_music *, wg_music_retain, (wg_music *)) \
	X(void, wg_music_release, (wg_music *)) \
	X(void, wg_music_set_path, (wg_music *, const char *)) \
	X(int32_t, wg_music_call, (wg_music *, const char *, const char *, wg_text *)) \
	X(int64_t, wg_music_render, (wg_music *, int64_t, const char *, float *)) \
	X(wg_music_voice *, wg_music_voice_create, (wg_music *)) \
	X(void, wg_music_voice_destroy, (wg_music_voice *)) \
	X(void, wg_music_voice_start, (wg_music_voice *)) \
	X(void, wg_music_voice_stop, (wg_music_voice *)) \
	X(int32_t, wg_music_voice_is_playing, (const wg_music_voice *)) \
	X(double, wg_music_voice_position, (const wg_music_voice *)) \
	X(int32_t, wg_music_voice_mix, (wg_music_voice *, float *, int32_t, float)) \
	X(int32_t, wg_music_voice_call, (wg_music_voice *, const char *, const char *, wg_text *)) \
	X(wg_reference *, wg_reference_create, (wg_runtime *)) \
	X(void, wg_reference_release, (wg_reference *)) \
	X(int32_t, wg_reference_call, (wg_reference *, const char *, const char *, wg_text *)) \
	X(void, wg_reference_set_clips, (wg_reference *, int32_t, wg_clip *const *, int32_t, const float *, int32_t, const char *)) \
	X(int64_t, wg_reference_render, (wg_reference *, const char *, const char *, int64_t, float *)) \
	X(wg_reference_voice *, wg_reference_voice_create, (wg_reference *)) \
	X(void, wg_reference_voice_destroy, (wg_reference_voice *)) \
	X(void, wg_reference_voice_start, (wg_reference_voice *)) \
	X(void, wg_reference_voice_stop, (wg_reference_voice *)) \
	X(int32_t, wg_reference_voice_is_playing, (const wg_reference_voice *)) \
	X(double, wg_reference_voice_position, (const wg_reference_voice *)) \
	X(int32_t, wg_reference_voice_mix, (wg_reference_voice *, float *, int32_t, float)) \
	X(void, wg_reference_voice_set_input, (wg_reference_voice *, const char *, double)) \
	X(double, wg_reference_voice_get_input, (const wg_reference_voice *, const char *)) \
	X(void, wg_duck_init, (wg_duck_state *)) \
	X(void, wg_duck_update, (wg_duck_state *, float, float, float, float, float, float, float)) \
	X(float, wg_hdr_update, (wg_runtime *, float, float, float, float)) \
	X(void, wg_hdr_reset, (wg_runtime *)) \
	X(void, wg_mix_blend_bus_level, (float, int32_t, const wg_snapshot_level *, int32_t, int32_t, float, float *, int32_t *)) \
	X(double, wg_mix_blend_effect_parameter, (int32_t, double, double, double)) \
	X(float, wg_mix_lin_to_db, (float)) \
	X(float, wg_mix_db_to_lin, (float)) \
	X(float, wg_mix_approach, (float, float, float, float)) \
	X(int32_t, wg_caption_pop, (wg_runtime *, wg_caption *)) \
	X(uint64_t, wg_caption_dropped_count, (void)) \
	X(void, wg_mix_stats_get, (wg_mix_stats *)) \
	X(void, wg_mix_stats_reset, (void)) \
	X(void, wg_audit_force_allocation, (int32_t)) \
	X(void, wg_audit_note_allocation, (void)) \
	X(void, wg_audit_scope_begin, (void)) \
	X(void, wg_audit_scope_end, (void)) \
	X(int32_t, wg_audit_scope_active, (void)) \
	X(wg_bank *, wg_bank_load, (wg_runtime *, const char *, wg_text *)) \
	X(void, wg_bank_release, (wg_bank *)) \
	X(int32_t, wg_bank_graph_count, (const wg_bank *)) \
	X(void, wg_bank_graph_name, (const wg_bank *, int32_t, wg_text *)) \
	X(wg_graph *, wg_bank_graph, (wg_bank *, const char *, void *)) \
	X(void, wg_memory_stats_get, (wg_memory_stats *)) \
	X(void, wg_memory_stats_reset, (void)) \
	X(void, wg_memory_set_budget, (int32_t, int64_t)) \
	X(int32_t, wg_stream_configure, (int32_t, int32_t)) \
	X(void, wg_stream_shutdown, (void))

#ifdef __cplusplus
}
#endif

#endif /* WAVEGRAPH_WG_H */
