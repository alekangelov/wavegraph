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

#if defined(WG_RUNTIME_STATIC)
/* The runtime linked as a static library (iOS, Web, consoles; docs:
 * platforms.md): define WG_RUNTIME_STATIC when building and including. */
#define WG_API
#elif defined(_WIN32)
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
	/* Allocator hooks (optional; see "Allocator hooks" below). When alloc
	 * and free are both set, every allocation the runtime library makes goes
	 * through them, tagged with a WG_ALLOC_* category. Called on the main
	 * thread and the runtime's loading/streaming threads, never on the audio
	 * thread, so they must be thread-safe. alignment is a power of two >= 16.
	 * Both must stay callable while any runtime object lives (blocks are
	 * freed through the hooks that made them). */
	void *alloc_user;
	void *(*alloc)(void *user, size_t size, size_t alignment, int32_t tag);
	void (*free)(void *user, void *ptr, size_t size, int32_t tag);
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

/* Tempo from gameplay (docs: music.md "Tempo from gameplay"). These
 * functions are additions to API version 1.
 *
 * Runs the music clock at bpm (over the segments' authored tempo maps; bpm
 * <= 0 goes back to them), ramping linearly in BPM over ramp_seconds of
 * output (0: at once). Main thread; the change starts at the playback's next
 * mix call and the ramp is sample-exact from there. The beat and bar grid,
 * transition and stinger sync points, beat/bar/marker events, the shared
 * clock (Music Clock and Quantize nodes) and MIDI tracks follow the heard
 * tempo. The pushed tempo is held to 0.25x..4x of the authored tempo.
 * wg_music_set_tempo sets every playback of the music (playing now, and the
 * starting tempo of later ones and of wg_music_render); the voice form sets
 * one playback. Audio clips (WG_MUSIC_TEMPO_*, per music):
 * CLOCK (default): a clip starts on its beat and plays at its recorded speed
 *   and pitch; it is not stretched, so a long stem drifts off the moved grid.
 * RESAMPLE: clips are resampled with the clock (varispeed): they stay on the
 *   grid and their pitch moves with the tempo (+12% tempo: about +2 semitones).
 * Offline renders take {"frame": n, "tempo": bpm, "ramp": s} and
 * {"frame": n, "tempo_mode": "clock" | "resample"} actions. */
enum {
	WG_MUSIC_TEMPO_CLOCK = 0,
	WG_MUSIC_TEMPO_RESAMPLE = 1
};
WG_API int32_t wg_music_set_tempo(wg_music *music, double bpm, double ramp_seconds);
WG_API int32_t wg_music_set_tempo_mode(wg_music *music, int32_t mode);
WG_API int32_t wg_music_voice_set_tempo(wg_music_voice *voice, double bpm, double ramp_seconds);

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
/* Banks, streaming and memory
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
/* Lip sync (docs: lipsync.md). These functions are additions to API version 1.
 *
 * A clip's lip sync lives in a .wgvisemes sidecar next to it (<clip file
 * name>.wgvisemes, text), made by `wgtool lipsync` or WaveGraph Studio. The
 * host attaches it when it loads the clip (wg_clip_attach_visemes). While a
 * voice's Play Clip node plays that clip, the audio thread publishes the
 * clip's playhead at the end of every mix; the game thread reads the mouth
 * shape there with wg_voice_get_visemes. The audio thread never allocates,
 * locks or waits for this, and the reads never block it. */

#define WG_VISEME_COUNT 15
/* The standard visemes, in wg_visemes.weights order. */
enum {
	WG_VISEME_SIL = 0,
	WG_VISEME_PP = 1, /* p b m */
	WG_VISEME_FF = 2, /* f v */
	WG_VISEME_TH = 3, /* th dh */
	WG_VISEME_DD = 4, /* t d */
	WG_VISEME_KK = 5, /* k g ng */
	WG_VISEME_CH = 6, /* ch j sh zh */
	WG_VISEME_SS = 7, /* s z */
	WG_VISEME_NN = 8, /* n l */
	WG_VISEME_RR = 9, /* r er */
	WG_VISEME_AA = 10, /* aa ae ah */
	WG_VISEME_E = 11, /* eh ey */
	WG_VISEME_IH = 12, /* ih iy y */
	WG_VISEME_OH = 13, /* ao ow */
	WG_VISEME_OU = 14, /* uw uh w */
};
/* Viseme sets for wg_visemes_map / wg_viseme_name. */
enum {
	WG_VISEME_SET_STANDARD = 0, /* the 15 visemes above */
	WG_VISEME_SET_ARKIT = 1, /* ARKit mouth blendshapes (jawOpen, mouthClose, mouthFunnel, ...) */
	WG_VISEME_SET_SIMPLE5 = 2, /* rest, A, E, O, M: 2D and stylized mouths */
};

typedef struct wg_visemes {
	uint32_t struct_size; /* sizeof(wg_visemes), set by the caller */
	int32_t active; /* 1 while the voice plays a clip that has lip sync */
	int32_t viseme; /* the strongest standard viseme (WG_VISEME_*) */
	int32_t key; /* index of the sidecar key in effect (-1: none) */
	float jaw_open; /* 0..1 */
	float weights[WG_VISEME_COUNT]; /* 0..1 each, summing to 1 (silence included) */
	double clip_time; /* seconds into the clip's audio */
} wg_visemes;

/* Main thread, right after wg_clip_create (before the clip is used): attaches
 * a sidecar's text to the clip. source / source_size: the clip file's bytes,
 * when the host has them (the editor), checked against the sidecar's hash;
 * NULL skips that check (an exported game only has the imported audio). The
 * clip's length is always checked. WG_OK; WG_ERR_PARSE for a malformed
 * sidecar, WG_ERR_FAILED for a stale one (the clip changed since the sidecar
 * was made), with the reason in r_error. Neither is attached. */
WG_API int32_t wg_clip_attach_visemes(wg_clip *clip, const char *text, const void *source, size_t source_size, wg_text *r_error);
WG_API int32_t wg_clip_has_visemes(const wg_clip *clip);
/* Game thread: the voice's mouth at its playhead (where the audio thread's
 * last mix left the clip), moved by ahead_seconds of output time, -1..1 (for
 * what the listener hears now: the time since that mix minus the output
 * latency, which is usually negative). Returns
 * 1 and fills r_out while the voice plays a clip with lip sync; otherwise 0,
 * with r_out at rest (silence). No allocation, no lock. */
WG_API int32_t wg_voice_get_visemes(const wg_voice *voice, double ahead_seconds, wg_visemes *r_out);
/* Any thread: the weights of another viseme set. Writes up to max values and
 * returns the set's size (0 for an unknown set). */
WG_API int32_t wg_visemes_map(const wg_visemes *visemes, int32_t set, float *r_weights, int32_t max);
WG_API int32_t wg_viseme_set_size(int32_t set);
WG_API const char *wg_viseme_name(int32_t set, int32_t index); /* static text; "" out of range */
/* Main thread: analyses audio (any rate, channels interleaved) and writes
 * the sidecar text into r_sidecar. name: the clip's file name; source: the
 * clip file's bytes for the sidecar's hash. */
WG_API int32_t wg_lipsync_analyze(const float *samples, int64_t frames, int32_t channels, double rate, const char *name, const void *source, size_t source_size, wg_text *r_sidecar);

/* ------------------------------------------------------------------------ */
/* DLC banks and packaging (docs: streaming.md "DLC and patch banks", "Godot
 * export"). These functions are additions to API version 1.
 *
 * A bank has a name and a version (wgtool bank build --name --version). A
 * patch bank (--requires NAME[:MIN[:MAX]]) needs the banks it names loaded
 * first: wg_bank_load refuses it otherwise. Loaded, a patch adds its graphs,
 * overrides its bases' graphs of the same name, and overrides their clips by
 * name (base graphs that play a clip the patch has play the patch's clip).
 * wg_bank_find_graph looks a graph up across every loaded bank, newest first.
 * A bank counts as loaded while its handle or any graph made from it lives;
 * a patch keeps its bases loaded. Two versions of one bank name can't be
 * loaded at once. Clips may be Vorbis or Opus (decoded per voice). */

/* Host file access, for banks inside an archive (a Godot .pck): the runtime
 * reads through read() instead of opening a file. read is called on the
 * loading thread and, for streamed clips, on the runtime's I/O thread (one
 * call at a time, never on the audio thread). close is called once, when the
 * bank and every clip streaming from it are gone (it may be NULL). */
typedef struct wg_bank_io {
	uint32_t struct_size; /* sizeof(wg_bank_io) */
	void *user;
	uint64_t size; /* the file's size in bytes */
	/* Reads bytes at offset into dst. Returns 1 when every byte was read. */
	int32_t (*read)(void *user, uint64_t offset, void *dst, uint64_t bytes);
	void (*close)(void *user);
} wg_bank_io;

/* Loads a bank through io; name is for messages (the bank's own name is in
 * the file). On failure close is called before returning NULL. */
WG_API wg_bank *wg_bank_load_io(wg_runtime *rt, const wg_bank_io *io, const char *name, wg_text *r_error);
/* The bank's identity, format, hashes, graphs and media as JSON:
 * {"name", "version", "kind": "base"|"patch", "requires": [{"name",
 * "min_version", "max_version"}], "format_version", "platform", "mix_rate",
 * "file_size", "resident_hash", "decoded_hash", "stream_hash" (hex),
 * "graphs": [...], "media": [{"name", "kind", "codec", ...}]}. */
WG_API void wg_bank_describe(const wg_bank *bank, wg_text *r_json);
/* The same for a bank file, without loading it. WG_OK, or an error code with
 * the reason in r_json. */
WG_API int32_t wg_bank_describe_file(const char *path, wg_text *r_json);
/* The same through host file callbacks (closes io before returning). */
WG_API int32_t wg_bank_describe_io(const wg_bank_io *io, wg_text *r_json);
/* Releases the handle unless a loaded patch still requires this bank: then
 * WG_ERR_UNAVAILABLE with the reason, and the handle stays valid. */
WG_API int32_t wg_bank_unload(wg_bank *bank, wg_text *r_error);
/* The loaded banks in load order: [{"name", "version", "kind", "source",
 * "graphs", "rebound"}] (rebound: base graphs this patch replays with its clips). */
WG_API void wg_bank_list(wg_runtime *rt, wg_text *r_json);
/* A new graph handle for the graph named name (res:// path) from the newest
 * loaded bank that has it (a patch before its base), or NULL. */
WG_API wg_graph *wg_bank_find_graph(wg_runtime *rt, const char *name, void *object_user);

/* ------------------------------------------------------------------------ */
/* Voice states and reasons (docs: mixing.md, "Voice states"). These
 * functions are additions to API version 1. A voice that ends early says
 * why: stolen by its category's limit (the steal policy that chose it),
 * refused at start (the category was full and kept its voices, or every
 * playing voice outranked it), or cut by the host (stopped or freed while
 * playing). A playing voice that renders virtually reads as WG_VOICE_VIRTUAL
 * with the time it spent virtual. */

enum {
	WG_VOICE_FREE = 0, /* never started */
	WG_VOICE_PLAYING = 1,
	WG_VOICE_ENDED = 2, /* finished on its own */
	WG_VOICE_STOPPED = 3, /* wg_voice_stop() */
	WG_VOICE_CUT = 4, /* the host released it while it played (a player stopped or freed) */
	WG_VOICE_STOLEN = 5, /* its category's voice limit took it for a newer voice */
	WG_VOICE_REFUSED = 6, /* never played: its category refused it */
	WG_VOICE_VIRTUAL = 7, /* playing, rendering virtually (inaudible) */
};

enum {
	WG_REASON_NONE = 0,
	WG_REASON_STEAL_OLDEST = 1, /* stolen: policy oldest */
	WG_REASON_STEAL_QUIETEST = 2,
	WG_REASON_STEAL_FARTHEST = 3,
	WG_REASON_STEAL_LOWEST_PRIORITY = 4,
	WG_REASON_CATEGORY_FULL = 5, /* refused: policy refuse_new */
	WG_REASON_OUTRANKED = 6, /* refused: lowest_priority, every playing voice ranks higher */
	WG_REASON_INAUDIBLE = 7, /* virtual: audibility x category gain under the virtual threshold */
};

typedef struct wg_voice_status {
	uint32_t struct_size; /* sizeof(wg_voice_status), set by the caller */
	int32_t state; /* WG_VOICE_* */
	int32_t reason; /* WG_REASON_* (the latest: a voice that was virtual and then stolen says stolen) */
	int32_t priority;
	int32_t virtual_entries; /* times it went virtual */
	double virtual_seconds; /* time rendered virtually */
	float audibility_db; /* audibility x category gain at its last mix */
	float threshold_db; /* the virtual threshold then */
} wg_voice_status;

/* Any thread. WG_OK, or WG_ERR_INVALID for a null voice. */
WG_API int32_t wg_voice_get_status(const wg_voice *voice, wg_voice_status *r_status);
/* Static names: "playing", "stolen", ... and "limit_oldest", "category_full", ... ("" for none). */
WG_API const char *wg_voice_state_name(int32_t state);
WG_API const char *wg_voice_reason_name(int32_t reason);

/* ------------------------------------------------------------------------ */
/* Global states and parameters (docs: states.md). These functions are
 * additions to API version 1.
 *
 * One project-wide store: state groups (each in one of its states: "combat"
 * off / on, a footstep "surface") and global game parameters (one float
 * each). Every graph reads them through Global State / Global Parameter
 * nodes and a music follows a group (its follow_group) and global parameters
 * (follow_parameters). Each voice picks a change up at the start of its next
 * mix call and applies it on that call's first sample, or on the exact
 * sample of the next beat or bar of the playing music when the group's
 * transition syncs to it. Definitions (states, defaults, per-group
 * transitions: fade and sync, parameter ranges and smoothing) come from the
 * project's states file (deterministic JSON). Setting a group, state or
 * parameter that isn't defined creates it (main thread). Main thread unless
 * marked; reads never block the audio thread. */

/* Loads the project's definitions (states file text). reset: every group and
 * parameter back to its default; otherwise current values are kept where
 * they are still valid. WG_OK; WG_ERR_PARSE with the reason in r_error. */
WG_API int32_t wg_states_load(wg_runtime *rt, const char *json, int32_t reset, wg_text *r_error);
/* The definitions in force (the loaded file plus groups, states and
 * parameters created on the fly), as states file text. */
WG_API void wg_states_save(wg_runtime *rt, wg_text *r_json);
/* Every group and parameter back to its default. */
WG_API void wg_states_reset(wg_runtime *rt);
/* Typed JSON: {"groups": {name: {state, previous, states, defined,
 * generation}}, "parameters": {name: {value, min, max, default, defined}}}. */
WG_API void wg_states_snapshot(wg_runtime *rt, wg_text *r_json);
/* Any thread: bumped by every change (poll it to notice changes). */
WG_API uint64_t wg_states_changes(wg_runtime *rt);
/* Puts a group in a state. WG_OK (also when it already was in it);
 * WG_ERR_INVALID for a name that isn't an identifier or a full table.
 * r_changed (may be NULL): 1 when the state changed. */
WG_API int32_t wg_state_set(wg_runtime *rt, const char *group, const char *state, int32_t *r_changed);
/* The group's current state into r_state; WG_ERR_NOT_FOUND when the group
 * doesn't exist ("" while it has no state). */
WG_API int32_t wg_state_get(wg_runtime *rt, const char *group, wg_text *r_state);
/* Sets a global parameter (clamped to its defined range). WG_OK or
 * WG_ERR_INVALID. */
WG_API int32_t wg_global_param_set(wg_runtime *rt, const char *name, double value);
/* Its value; 0 (WG_ERR_NOT_FOUND in r_result, may be NULL) when missing. */
WG_API double wg_global_param_get(wg_runtime *rt, const char *name, int32_t *r_result);

/* ------------------------------------------------------------------------ */
/* Dialogue: line tables, languages and late-bound media (docs: dialogue.md).
 * These functions are additions to API version 1.
 *
 * A dialogue table (.wgdialogue, deterministic JSON) lists voice lines (id,
 * speaker, text, file, duration, notes, tags, subtitle cues and an optional
 * lip sync sidecar per language) and conversations (lines with branches on
 * conditions). wg_dialogue_line_graph() turns a line id into a graph that
 * plays it in the current language. Per language it tries, in order: media
 * bound at run time (wg_dialogue_set_media*: DLC, user content, TTS), a
 * loaded per-language bank (`wgtool bank build --language L`), then the
 * table's file through the host's clip loader; then the next language of the
 * fallback chain (the language, its "fallback" list, its base language, the
 * table's default). When nothing has audio it plays a placeholder as long as
 * the text takes to read (a soft murmur, or silence), so subtitles and
 * line-finished timing still work. The graph shows the line's text through a
 * Caption node (wg_caption_pop), and the info JSON carries the text, subtitle
 * cues, speaker, the language and source used, the duration and the lip sync
 * sidecar path. Main thread only. */

typedef struct wg_dialogue wg_dialogue;

WG_API wg_dialogue *wg_dialogue_create(wg_runtime *rt);
/* Also releases the banks it loaded and the media bound to it (graphs still
 * playing keep what they use). */
WG_API void wg_dialogue_release(wg_dialogue *dialogue);
/* Replaces the table with .wgdialogue text. WG_OK, or WG_ERR_PARSE /
 * WG_ERR_INVALID with the reason in r_error. */
WG_API int32_t wg_dialogue_load_text(wg_dialogue *dialogue, const char *text, wg_text *r_error);
WG_API void wg_dialogue_to_text(const wg_dialogue *dialogue, wg_text *r_text);
/* "fr", "pt-BR"... ("" = the table's default). WG_ERR_NOT_FOUND when neither
 * the table nor a loaded bank knows the language (it is set anyway and lines
 * play down the fallback chain). */
WG_API int32_t wg_dialogue_set_language(wg_dialogue *dialogue, const char *language);
WG_API void wg_dialogue_get_language(const wg_dialogue *dialogue, wg_text *r_language);
/* What a line would play, without loading audio (typed JSON object: id,
 * speaker, speaker_name, text, text_language, language, source ("media",
 * "bank", "file", "placeholder" or "none"), file, duration, cues, visemes,
 * tags). WG_ERR_NOT_FOUND for an unknown id. */
WG_API int32_t wg_dialogue_resolve(wg_dialogue *dialogue, const char *line_id, wg_text *r_json);
/* A new graph (release with wg_graph_release; object_user as in
 * wg_graph_create) that plays the line in the current language, compiled and
 * ready for wg_voice_create. r_info: the resolve JSON for what it actually
 * plays (plus "tried": the languages tried). NULL for an unknown id, or when
 * the table's placeholder is "none" and no language has audio. */
WG_API wg_graph *wg_dialogue_line_graph(wg_dialogue *dialogue, const char *line_id, void *object_user, wg_text *r_info);
/* Loads a per-language dialogue bank. WG_OK with {"path", "languages",
 * "lines"} in r_result, or an error code with the reason. */
WG_API int32_t wg_dialogue_load_bank(wg_dialogue *dialogue, const char *path, wg_text *r_result);
/* Unloads the banks holding a language (or loaded from a path; NULL or "":
 * all). Returns how many were unloaded. */
WG_API int32_t wg_dialogue_unload_banks(wg_dialogue *dialogue, const char *language_or_path);
/* Late-bound media: a file the runtime decodes itself (WAV, Ogg Vorbis, MP3,
 * FLAC; an OS path, not known at build time) or a clip the host made (TTS
 * output), for one line in one language. It wins over banks and the table.
 * NULL / "" removes it. WG_ERR_NOT_FOUND when the table has no such line
 * (it is bound anyway, for a table loaded later). */
WG_API int32_t wg_dialogue_set_media(wg_dialogue *dialogue, const char *line_id, const char *language, const char *file);
WG_API int32_t wg_dialogue_set_media_clip(wg_dialogue *dialogue, const char *line_id, const char *language, wg_clip *clip);
/* Table editing, CSV/TSV, reports, conversations and variables (typed JSON;
 * methods in docs/dialogue.md). */
WG_API int32_t wg_dialogue_call(wg_dialogue *dialogue, const char *method, const char *args_json, wg_text *r_result);

/* ------------------------------------------------------------------------ */
/* Voice mixers: many voices on game objects into one output (docs:
 * runtime.md "Voice mixers"). These functions are additions to API version 1.
 *
 * A voice mixer sums any number of voices into one interleaved stereo buffer
 * on the audio thread, each with its own gains, so a host plays hundreds of
 * sounds on game objects through one output stream (one per bus) instead of
 * one engine player per sound. Once per game frame the host passes the
 * listener and every voice's emitter (position, velocity, volume,
 * attenuation) in one batch: the mixer computes distance, direction and
 * approach speed, sets the voice's spatial inputs (_wg_distance,
 * _wg_azimuth, _wg_elevation, _wg_approach, _wg_occlusion, _wg_room,
 * _wg_source, when the graph has them), its attenuation and stereo pan
 * gains (ramped over the next mix, so moves never click), and the
 * audibility and distance that virtual voices and stealing use. Voices are
 * admitted through the voice registry (category limits and stealing) like
 * any other voice. */

typedef struct wg_voice_mixer wg_voice_mixer;

/* Distance attenuation models (wg_emitter.attenuation). */
enum {
	WG_ATTENUATION_NONE = 0,
	WG_ATTENUATION_INVERSE = 1, /* unit_size / distance (Godot 3D default) */
	WG_ATTENUATION_INVERSE_SQUARE = 2, /* (unit_size / distance)^2 */
	WG_ATTENUATION_LOGARITHMIC = 3, /* -20 dB * log10(distance / unit_size) */
	WG_ATTENUATION_LINEAR = 4, /* (1 - distance / max_distance)^exponent (Godot 2D) */
};

/* The listener: position and orthonormal basis (right, up, back: Godot's
 * basis.x, .y, .z; ahead is -back), velocity in units per second. */
typedef struct wg_listener {
	float position[3];
	float right[3];
	float up[3];
	float back[3];
	float velocity[3];
} wg_listener;

/* One voice's emitter for a frame. */
typedef struct wg_emitter {
	int32_t slot; /* from wg_voice_mixer_add (ignored by add) */
	int32_t spatial; /* 0: no position: both gains = volume, spatial inputs untouched */
	float position[3];
	float velocity[3]; /* units per second */
	float volume; /* linear */
	float occlusion; /* 0..1, to _wg_occlusion (the graph decides what it does) */
	int32_t room; /* to _wg_room */
	int32_t source; /* to _wg_source */
	int32_t attenuation; /* WG_ATTENUATION_* */
	float unit_size; /* distance of full volume (INVERSE, INVERSE_SQUARE, LOGARITHMIC) */
	float max_distance; /* beyond it the voice is silent; 0: no limit (LINEAR needs one) */
	float exponent; /* LINEAR's curve */
	float max_gain; /* attenuation ceiling, linear (Godot's max_db 3 dB: 1.413) */
	float panning; /* 0: centred .. 1: full equal-power pan by azimuth */
} wg_emitter;

typedef struct wg_voice_mixer_stats {
	uint32_t struct_size; /* sizeof(wg_voice_mixer_stats), set by the caller */
	int32_t voices; /* in the mixer (playing or fading out) */
	int32_t voices_mixed; /* rendered by the last mix */
	int32_t capacity;
	uint64_t calls; /* wg_voice_mixer_mix calls */
	uint64_t frames;
	uint64_t ns_total; /* time inside wg_voice_mixer_mix, voices included */
	uint64_t ns_max; /* the slowest call */
	uint64_t ns_update; /* main thread: time inside wg_voice_mixer_update */
	uint64_t updates;
	/* 2.3: callers built against 2.2 pass the smaller struct_size and don't get these. */
	int32_t threads; /* threads that render voices (wg_voice_mixer_set_threads); 1: the audio thread alone */
	uint64_t parallel_calls; /* mix calls that rendered on several threads */
	uint64_t ns_wait; /* audio thread: time waiting for workers to finish voices they had started */
} wg_voice_mixer_stats;

/* Main thread. capacity: voices at once; max_frames: the largest mix call
 * without splitting (the scratch is allocated here, never while mixing). */
WG_API wg_voice_mixer *wg_voice_mixer_create(int32_t capacity, int32_t max_frames);
/* Main thread, once no thread mixes it any more: destroys it and every voice
 * still in it. */
WG_API void wg_voice_mixer_destroy(wg_voice_mixer *mixer);
/* Main thread: sets the voice's spatial inputs and gains from listener and
 * emitter (either may be NULL: no spatial values), starts it (admission:
 * the category may steal another voice or refuse this one) and adds it.
 * Returns its slot (>= 0); the mixer then owns the voice: the host may keep
 * calling wg_voice_set_input / wg_voice_fire / wg_voice_get_* on it until
 * wg_voice_mixer_collect reports the slot, and never destroys it itself.
 * -1: the mixer is full; -2: the category refused the voice. On failure the
 * caller still owns the voice. */
WG_API int32_t wg_voice_mixer_add(wg_voice_mixer *mixer, wg_voice *voice, const wg_listener *listener, const wg_emitter *emitter);
/* Main thread: one frame's update for count voices (wg_emitter.slot). */
WG_API void wg_voice_mixer_update(wg_voice_mixer *mixer, const wg_listener *listener, const wg_emitter *emitters, int32_t count);
/* Main thread: fades the voice out over fade_seconds (at least 2 ms) and
 * stops it. */
WG_API void wg_voice_mixer_stop(wg_voice_mixer *mixer, int32_t slot, double fade_seconds);
/* Main thread: destroys the voices that finished (ended, stolen, or
 * stopped and faded out), writes up to max of their slots and returns how
 * many it wrote; the rest wait for the next call. A reported slot can be
 * reused by the next wg_voice_mixer_add. */
WG_API int32_t wg_voice_mixer_collect(wg_voice_mixer *mixer, int32_t *r_slots, int32_t max);
/* AUDIO THREAD: renders every voice and sums them, with their gains, into
 * out (frames interleaved stereo frames, overwritten). Returns frames. */
WG_API int32_t wg_voice_mixer_mix(wg_voice_mixer *mixer, float *out, int32_t frames, float rate_scale);
/* Any thread: the gains the slot's voice is moving to (0, 0 for a free slot). */
WG_API void wg_voice_mixer_gains(const wg_voice_mixer *mixer, int32_t slot, float *r_left, float *r_right);
WG_API void wg_voice_mixer_stats_get(const wg_voice_mixer *mixer, wg_voice_mixer_stats *r_stats);
/* The voice's id in its graph's voice trace (wg_graph_call "get_voice_trace"
 * records' "id"), so a host can say which object a traced voice belongs to.
 * -1 for none. */
WG_API int64_t wg_voice_trace_id(const wg_voice *voice);

/* ------------------------------------------------------------------------ */
/* Spatial: speaker layouts, multichannel panning and downmix, propagation
 * through rooms and portals, early reflections (docs: output.md, world.md
 * "Rooms, portals and reflections"). These functions are additions to API
 * version 1.
 *
 * Graphs render stereo. Multichannel output places a voice's stereo output
 * in a speaker layout up to 7.1.4: as a bed (L/R to the front pair) or as a
 * positioned source (VBAP at an azimuth and elevation). wg_voice_mix is
 * unchanged; wg_voice_mix_multi with WG_LAYOUT_STEREO and WG_PAN_BED gives
 * the same bits. Conventions: azimuth in degrees, 0 ahead, + right, ±180
 * behind; elevation in degrees, + up; positions in the game's units with y
 * up (Godot's). Everything here is deterministic and never allocates. */

/* Speaker layouts. Channel orders (WAVEFORMATEXTENSIBLE / SMPTE):
 *   STEREO  L R
 *   5_1     L R C LFE Ls Rs                 (Ls/Rs at ±110)
 *   7_1     L R C LFE Lrs Rrs Lss Rss       (rear ±150, side ±90)
 *   7_1_4   7.1 + Ltf Rtf Ltr Rtr           (height ±45 / ±135, 45 up) */
enum {
	WG_LAYOUT_STEREO = 0,
	WG_LAYOUT_5_1 = 1,
	WG_LAYOUT_7_1 = 2,
	WG_LAYOUT_7_1_4 = 3,
	WG_LAYOUT_COUNT = 4,
};
#define WG_MAX_CHANNELS 12

/* Pan modes (wg_pan.mode). */
enum {
	WG_PAN_BED = 0, /* L to the front left, R to the front right */
	WG_PAN_POSITION = 1, /* VBAP at azimuth/elevation; width splits L and R */
};

typedef struct wg_speaker {
	const char *name; /* static text: "L", "Rss", "Ltf", ... */
	float azimuth;
	float elevation;
	int32_t lfe; /* 1 for the LFE channel (never panned to) */
} wg_speaker;

typedef struct wg_pan {
	uint32_t struct_size; /* sizeof(wg_pan), set by the caller */
	int32_t mode; /* WG_PAN_* */
	float azimuth;
	float elevation;
	float width; /* degrees between L and R; 0: the mono mix at one point */
	float spread; /* 0-1: widens the source up to ±90 degrees */
	float lfe; /* linear send of the mono mix to the LFE channel */
} wg_pan;

/* Per-source pan state: gains ramp from the last call to the new ones, so a
 * moving source never clicks. Zero it (or wg_pan_state_reset) before the
 * first call; the first call jumps. */
typedef struct wg_pan_state {
	float gains[2][WG_MAX_CHANNELS];
	int32_t primed;
} wg_pan_state;

/* Channels of a layout (0: unknown layout). */
WG_API int32_t wg_layout_channels(int32_t layout);
/* One speaker of a layout. WG_OK or WG_ERR_INVALID. */
WG_API int32_t wg_layout_speaker(int32_t layout, int32_t channel, wg_speaker *r_speaker);
/* Unit-power gains for a direction (sum of squares 1; LFE 0). Writes up to
 * max gains; returns the layout's channel count (0: unknown layout).
 * Horizontal layouts pan on the ear-level ring (stereo folds the rear to the
 * front); 7.1.4 pans in 3D (below the horizon folds to it). */
WG_API int32_t wg_pan_gains(int32_t layout, float azimuth, float elevation, float spread, float *r_gains, int32_t max);
/* Downmix (or placement into a bigger layout) as a to_channels x
 * from_channels row-major matrix: 7.1.4 -> 7.1 folds heights into the ear
 * level at -3 dB, 7.1 -> 5.1 sums side and rear at -3 dB, 5.1 -> stereo is
 * ITU-R BS.775 (C and surrounds at -3 dB, LFE dropped); bigger steps chain.
 * Writes up to max values; returns to x from (0: unknown layout). */
WG_API int32_t wg_downmix_matrix(int32_t from_layout, int32_t to_layout, float *r_matrix, int32_t max);
/* AUDIO THREAD. Applies wg_downmix_matrix to interleaved frames (in and out
 * must not overlap). Returns the output channel count (0: unknown layout). */
WG_API int32_t wg_downmix(int32_t from_layout, int32_t to_layout, const float *in, float *out, int32_t frames);
WG_API void wg_pan_state_reset(wg_pan_state *state);
/* AUDIO THREAD. Interleaved stereo in, interleaved layout channels out
 * (overwritten). pan NULL: WG_PAN_BED. Returns the channel count. */
WG_API int32_t wg_pan_mix(const float *stereo, int32_t frames, int32_t layout, const wg_pan *pan, wg_pan_state *state, float *out);
/* AUDIO THREAD: wg_voice_mix into a layout: renders up to frames frames,
 * writes frames x wg_layout_channels(layout) interleaved floats (the rest of
 * the buffer is zeroed). state: this voice's pan state (NULL: no ramp).
 * Returns the frames written (fewer: the voice ended). */
WG_API int32_t wg_voice_mix_multi(wg_voice *voice, float *out, int32_t frames, float rate_scale, int32_t layout, const wg_pan *pan, wg_pan_state *state);

/* Propagation through portals. A portal is an opening (a rectangle) between
 * two rooms; room ids are the host's (0: outside every room). */
typedef struct wg_portal {
	float center[3];
	float normal[3]; /* unit, either side */
	float right[3]; /* unit, in the opening's plane */
	float half_width; /* along right */
	float half_height; /* along normal x right */
	int32_t room_a;
	int32_t room_b;
	float open; /* 0 (closed, impassable) .. 1 */
} wg_portal;

#define WG_MAX_PATH_PORTALS 8

typedef struct wg_propagation_path {
	int32_t found; /* 1: a path exists (same room: the direct path) */
	int32_t portal_count;
	int32_t portals[WG_MAX_PATH_PORTALS]; /* indices into the portals passed in */
	float points[WG_MAX_PATH_PORTALS][3]; /* where the path crosses each opening */
	float distance; /* along the path */
	float direct_distance; /* straight line */
	float bend_degrees; /* summed bend around the openings' edges */
	float diffraction; /* bend / 180, 0-1 (Spatial Info's Diffraction) */
	float gain; /* diffraction loss x the portals' openness, linear */
	float cutoff_hz; /* the diffraction low-pass */
	float virtual_position[3]; /* the apparent source: towards the last opening, at path distance */
} wg_propagation_path;

/* Diffraction loss for a path bending by bend_degrees around edges:
 * -20 dB x bend/180, low-pass at 20 kHz x 2^(-6.5 x bend/180). */
WG_API void wg_diffraction_model(float bend_degrees, float *r_gain, float *r_cutoff_hz);
/* The loudest path from the source's room to the listener's through at most
 * max_portals (1-8) open portals, each opening's crossing point pulled tight.
 * Returns found (0: no open path; the host then treats walls as occlusion). */
WG_API int32_t wg_propagation_solve(const wg_portal *portals, int32_t count, int32_t source_room, const float source[3], int32_t listener_room, const float listener[3], int32_t max_portals, wg_propagation_path *r_path);

/* Early reflections: first-order image sources off a box room's faces. */
typedef struct wg_acoustic_box {
	float center[3];
	float axes[3][3]; /* unit x, y, z axes */
	float half_extents[3];
	/* Energy absorption 0-1 per face (-x, +x, -y floor, +y ceiling, -z, +z)
	 * at 125 Hz, 1 kHz and 4 kHz. */
	float absorption[6][3];
} wg_acoustic_box;

typedef struct wg_reflection_tap {
	float delay_ms; /* after the direct sound */
	float gain; /* linear, relative to the direct sound */
	float azimuth; /* listener-relative */
	float elevation;
	float cutoff_hz; /* the surface's high-frequency loss */
} wg_reflection_tap;

#define WG_MAX_REFLECTION_TAPS 8

/* Taps for a source and listener both inside the box (else 0). listener_basis:
 * the listener's right, up and back axes. speed_of_sound <= 1: 343. Returns
 * the taps written (up to 6). */
WG_API int32_t wg_reflections_image_source(const wg_acoustic_box *room, const float source[3], const float listener[3], const float listener_basis[3][3], float speed_of_sound, wg_reflection_tap *r_taps, int32_t max);
/* The reflection table the Early Reflections node reads (a voice's
 * _wg_reflections input names its slot). Slots 1..256; 0: the table is full.
 * Set and release on the main thread; the audio thread reads without locks. */
WG_API int32_t wg_reflections_acquire(void);
WG_API void wg_reflections_release(int32_t slot);
WG_API int32_t wg_reflections_set(int32_t slot, const wg_reflection_tap *taps, int32_t count);

/* ------------------------------------------------------------------------ */
/* Engine hosts: resource paths and audio files (docs: engines.md). These
 * functions are additions to API version 1.
 *
 * For hosts without their own audio importer (the Unreal and Unity plugins,
 * tools, tests): the same file loader `wgtool render` uses. res:// maps to a
 * project folder; WAV, Ogg Vorbis, MP3 and FLAC files decode and resample to
 * the mix rate; a .wgvisemes sidecar next to a file attaches to its clip. A
 * host's wg_host.load_clip can simply return wg_clip_load_file(path, ...),
 * and then renders bit for bit what wgtool renders. Main thread only. */

/* The folder res:// points at ("" or NULL: paths are used as they are). */
WG_API void wg_resource_root_set(const char *dir);
WG_API void wg_resource_root_get(wg_text *r_dir);
/* res://a/b.wav -> <root>/a/b.wav (uid:// resolved first); other paths unchanged. */
WG_API void wg_resource_resolve(const char *path, wg_text *r_path);
/* Decodes the file at path (res:// or an OS path) into a new clip at
 * mix_rate (release with wg_clip_release). NULL with *r_missing = 1 when the
 * file doesn't exist, or NULL with the reason in r_error when it can't be
 * decoded (r_error and r_missing may be NULL). */
WG_API wg_clip *wg_clip_load_file(const char *path, double mix_rate, wg_text *r_error, int32_t *r_missing);

/* ------------------------------------------------------------------------ */
/* Platforms (docs: platforms.md). These functions are additions to API
 * version 1. A runtime built without threads (Web without pthreads, or
 * -DWG_RUNTIME_THREADS=OFF) has no streaming I/O thread: the host calls
 * wg_stream_pump once per frame on its main thread, never on the audio
 * thread. Builds with the thread may call it too (it then does nothing
 * the thread wouldn't have done). */

/* 1 when the runtime runs its own streaming I/O thread, 0 when the host pumps. */
WG_API int32_t wg_runtime_threads(void);
/* One pass of streaming I/O on the caller's thread. Returns 1 when it read
 * anything. Main thread (any thread but the audio thread). */
WG_API int32_t wg_stream_pump(void);
/* Static text naming the build: "<os>-<cpu> <simd> <threads|nothreads>
 * <shared|static>", e.g. "android-arm64 neon threads shared". */
WG_API const char *wg_platform_string(void);

/* ------------------------------------------------------------------------ */
/* Object audio, binaural and ambisonics (docs: objects.md). These functions
 * are additions to API version 1.
 *
 * - Binaural: HRTF rendering for headphones on every platform (the built-in
 *   MIT KEMAR set, interpolated between its 710 measured directions;
 *   partitioned convolution; near-field and air-absorption cues). Latency:
 *   64 frames.
 * - Ambisonics: first to third order beds, AmbiX (ACN channel order, SN3D):
 *   encode, rotate with the listener, decode to any speaker layout (AllRAD)
 *   or to binaural; AmbiX clips.
 * - Object scenes: a mix split into a bed (a layout up to 7.1.4) and
 *   objects (mono, with position, size and gain). Object sources become
 *   objects while the budget allows (picked by priority, then audibility);
 *   the rest fold into the bed at their position with a 10 ms crossfade, so
 *   nothing clicks. A scene renders to the bed + objects (for an object
 *   renderer or an ADM export), to any speaker layout, or to binaural.
 * - Object outputs: Windows spatial audio (ISpatialAudioClient: static bed
 *   channels plus dynamic objects, working with whatever spatial format the
 *   user picked in Windows: Windows Sonic for Headphones, or Dolby Atmos for
 *   Headphones / Home Theater and DTS when installed) on its own output
 *   thread that pulls the scene, recovering from device and format changes;
 *   or a null output (same thread and hand-off, no sound) for tests.
 * - ADM BWF export of a scene (ITU-R BS.2076 in a Broadcast Wave file: axml
 *   and chna chunks).
 * Conventions as in "Spatial" (azimuth + right, elevation + up, degrees).
 * Functions marked AUDIO THREAD never allocate, lock or log. */

#define WG_TARGET_BINAURAL 100 /* a render target besides WG_LAYOUT_* */
#define WG_AMBI_MAX_ORDER 3
#define WG_AMBI_MAX_CHANNELS 16

/* Binaural rendering of one source. */
typedef struct wg_binaural wg_binaural;

typedef struct wg_binaural_params {
	uint32_t struct_size; /* sizeof(wg_binaural_params) */
	float azimuth;
	float elevation;
	float distance; /* metres from the head; 0: far (no near-field or air cues) */
	float spread; /* 0-1: towards a wide, unlocalized image */
	float gain; /* linear */
	float air; /* air absorption (0 off, 1 normal) */
	float width; /* stereo input: degrees between L and R (0: the mono mix) */
} wg_binaural_params;

/* Main thread (the first call at a rate prepares the HRTF set, about 1 ms). */
WG_API wg_binaural *wg_binaural_create(double rate);
WG_API void wg_binaural_destroy(wg_binaural *binaural);
WG_API void wg_binaural_reset(wg_binaural *binaural);
WG_API int32_t wg_binaural_latency(const wg_binaural *binaural);
/* AUDIO THREAD. Mono (channels 1) or stereo (2) interleaved in, stereo out;
 * add: 1 adds into out, 0 overwrites. Direction and spread apply per
 * 64-frame block with a crossfade; gain and distance ramp across the call.
 * Returns frames. */
WG_API int32_t wg_binaural_process(wg_binaural *binaural, const float *in, int32_t channels, int32_t frames, const wg_binaural_params *params, float *out, int32_t add);
/* AUDIO THREAD. Renders a voice and places it binaurally (overwrites out,
 * zero after the voice ends). Returns the frames the voice rendered. */
WG_API int32_t wg_voice_mix_binaural(wg_voice *voice, float *out, int32_t frames, float rate_scale, const wg_binaural_params *params, wg_binaural *binaural);
/* The HRTF set: {"name", "credit", "directions", "elevation_min",
 * "elevation_max", "taps_44100", "licence"}. */
WG_API void wg_hrtf_info(wg_text *r_json);

/* Ambisonics. Channels per order: (order + 1)^2. */
WG_API int32_t wg_ambi_channels(int32_t order);
/* Encoding gains (ACN/SN3D) for a direction. Returns the channel count. */
WG_API int32_t wg_ambi_encode_gains(int32_t order, float azimuth, float elevation, float *r_gains, int32_t max);

typedef struct wg_ambi_encoder {
	float gains[WG_AMBI_MAX_CHANNELS];
	int32_t primed;
} wg_ambi_encoder; /* zero it before the first call */

/* AUDIO THREAD. Adds a mono source at a direction into a bed (interleaved,
 * wg_ambi_channels(order) per frame); gains ramp across the call; spread
 * (0-1) lowers the higher orders. Returns the channel count. */
WG_API int32_t wg_ambi_encode(const float *mono, int32_t frames, int32_t order, float azimuth, float elevation, float spread, float gain, wg_ambi_encoder *state, float *bed);
/* The rotation (channels x channels, row-major) that turns a bed into the
 * frame of a listener with this yaw (+ right), pitch (+ up), roll (+ right
 * ear down), degrees; or with this basis (the listener's right, up and back
 * axes in world space, Godot's y up). Main thread. Returns the count. */
WG_API int32_t wg_ambi_rotation(int32_t order, float yaw, float pitch, float roll, float *r_matrix, int32_t max);
WG_API int32_t wg_ambi_rotation_basis(int32_t order, const float basis[3][3], float *r_matrix, int32_t max);
/* The AllRAD decoder (layout channels x channels, row-major; max-rE,
 * unit power on average). Returns the count (0: bad order or layout). */
WG_API int32_t wg_ambi_decoder_matrix(int32_t order, int32_t layout, float *r_matrix, int32_t max);

/* An AmbiX clip (4, 9 or 16 channels, ACN/SN3D), resampled to a rate at
 * load. Reference counted. */
typedef struct wg_ambi_clip wg_ambi_clip;
WG_API wg_ambi_clip *wg_ambix_load(const char *path, double rate, wg_text *r_error);
WG_API wg_ambi_clip *wg_ambix_from_samples(const float *samples, int64_t frames, int32_t channels, double from_rate, double rate, wg_text *r_error);
WG_API void wg_ambi_clip_release(wg_ambi_clip *clip);
/* Order, frames and rate (any pointer may be NULL). WG_OK or WG_ERR_INVALID. */
WG_API int32_t wg_ambi_clip_info(const wg_ambi_clip *clip, int32_t *r_order, int64_t *r_frames, double *r_rate);

/* An ambisonic bed renderer: rotates with the listener and decodes to a
 * layout or WG_TARGET_BINAURAL; can play an AmbiX clip. */
typedef struct wg_ambi_bed wg_ambi_bed;
WG_API wg_ambi_bed *wg_ambi_bed_create(int32_t order, int32_t target, double rate);
WG_API void wg_ambi_bed_destroy(wg_ambi_bed *bed);
/* Output channels: the layout's, or 2 for binaural. */
WG_API int32_t wg_ambi_bed_out_channels(const wg_ambi_bed *bed);
/* Main thread: the listener's orientation (applied with a ramp over the
 * next call). */
WG_API int32_t wg_ambi_bed_set_rotation(wg_ambi_bed *bed, float yaw, float pitch, float roll);
WG_API int32_t wg_ambi_bed_set_listener(wg_ambi_bed *bed, const float basis[3][3]);
WG_API void wg_ambi_bed_set_gain(wg_ambi_bed *bed, float gain);
/* Main thread: the clip wg_ambi_bed_play plays (retained; NULL stops),
 * from its start, looping or not. Its order must not exceed the bed's
 * (lower orders play with the rest zero). */
WG_API int32_t wg_ambi_bed_set_clip(wg_ambi_bed *bed, wg_ambi_clip *clip, int32_t loop);
/* AUDIO THREAD. Decodes a bed in (interleaved, the bed's channels) into out
 * (overwritten). Returns frames. */
WG_API int32_t wg_ambi_bed_process(wg_ambi_bed *bed, const float *in, int32_t frames, float *out);
/* AUDIO THREAD. Plays the clip into out (overwritten; silence without one).
 * Returns the frames of clip played (fewer: it ended). */
WG_API int32_t wg_ambi_bed_play(wg_ambi_bed *bed, float *out, int32_t frames);

/* Object scenes. */
typedef struct wg_scene wg_scene;

enum {
	WG_SOURCE_BED = 0, /* panned into the bed (wg_pan modes) */
	WG_SOURCE_OBJECT = 1, /* an object while the budget allows */
};

typedef struct wg_scene_desc {
	uint32_t struct_size; /* sizeof(wg_scene_desc) */
	int32_t bed_layout; /* WG_LAYOUT_* (7.1.4 for object renderers) */
	int32_t max_objects; /* object slots, 0-128 (the budget can be lower) */
	int32_t max_frames; /* the largest render call */
	double rate;
} wg_scene_desc;

typedef struct wg_object_params {
	uint32_t struct_size; /* sizeof(wg_object_params) */
	float azimuth; /* listener-relative */
	float elevation;
	float distance; /* metres (0: unknown) */
	float spread; /* 0-1: the object's size */
	float gain; /* linear */
	int32_t priority; /* higher first when objects are scarce */
	int32_t pan_mode; /* bed sources: WG_PAN_BED or WG_PAN_POSITION */
	float width; /* bed sources: degrees between L and R */
	float lfe; /* bed sources: LFE send */
} wg_object_params;

typedef struct wg_object_slot {
	int32_t source; /* 0: free */
	float azimuth;
	float elevation;
	float distance;
	float spread;
	float level; /* RMS of the last render */
	const float *samples; /* mono, the frames of the last render */
} wg_object_slot;

/* Renders up to frames stereo frames; returns how many (fewer: ended). */
typedef int32_t (*wg_render_fn)(void *user, float *stereo, int32_t frames);

WG_API wg_scene *wg_scene_create(const wg_scene_desc *desc);
/* Close its outputs first. */
WG_API void wg_scene_destroy(wg_scene *scene);
/* Main thread. A source the scene pulls on its render thread; the voice (or
 * user) must stay valid until wg_scene_collect returns its id. Returns the
 * id (1-256), 0 when full. */
WG_API int32_t wg_scene_add_voice(wg_scene *scene, wg_voice *voice, int32_t kind);
WG_API int32_t wg_scene_add_source(wg_scene *scene, int32_t kind, wg_render_fn render, void *user);
WG_API int32_t wg_scene_set(wg_scene *scene, int32_t id, const wg_object_params *params);
/* Fades the source out (10 ms), then it is finished. */
WG_API int32_t wg_scene_remove(wg_scene *scene, int32_t id);
/* Main thread: ids of finished sources (removed or ended), freed for reuse. */
WG_API int32_t wg_scene_collect(wg_scene *scene, int32_t *r_ids, int32_t max);
/* The object budget (0..max_objects); outputs set it from the platform. */
WG_API void wg_scene_set_budget(wg_scene *scene, int32_t budget);
/* 1 while the source plays as an object (not folded into the bed). */
WG_API int32_t wg_scene_is_object(const wg_scene *scene, int32_t id);
/* AUDIO THREAD (the scene's render thread; not while an output pulls it).
 * Renders frames (<= max_frames) into the bed and the slots. */
WG_API int32_t wg_scene_render(wg_scene *scene, int32_t frames);
/* AUDIO THREAD. Renders and mixes into a layout or WG_TARGET_BINAURAL
 * (interleaved, overwritten). Returns the output channels. */
WG_API int32_t wg_scene_render_to(wg_scene *scene, int32_t frames, int32_t target, float *out);
/* After a render: the bed (interleaved; r_channels may be NULL) and slots. */
WG_API const float *wg_scene_bed(const wg_scene *scene, int32_t *r_channels);
WG_API int32_t wg_scene_slot_count(const wg_scene *scene);
WG_API int32_t wg_scene_slot(const wg_scene *scene, int32_t index, wg_object_slot *r_slot);
/* {"sources", "objects", "folded", "budget", "bed_layout", "bed_level": [...]} */
WG_API void wg_scene_stats(const wg_scene *scene, wg_text *r_json);
/* Main thread: renders seconds offline (the scene must not be playing on
 * an output) and writes an ADM BWF file (24-bit, or 32-bit float when
 * float32): the bed and one object per slot that sounded. r_result:
 * {"path", "frames", "tracks", "objects"} or the error. */
WG_API int32_t wg_scene_export_adm(wg_scene *scene, double seconds, const char *path, int32_t float32, wg_text *r_result);
/* Parses an ADM BWF file: {"rate", "channels", "bits", "frames", "chna_tracks",
 * "programme", "xml_well_formed", "bext", "direct_speakers", "speaker_labels",
 * "objects": [{"name", "blocks", "azimuth", "elevation", "width"}]}. */
WG_API int32_t wg_adm_inspect(const char *path, wg_text *r_json);

/* Object outputs: a device that pulls a scene on its own thread. */
enum {
	WG_DEVICE_NULL = 0, /* no sound: same thread and hand-off, keeps a capture */
	WG_DEVICE_WINDOWS_SPATIAL = 1,
};

typedef struct wg_object_output wg_object_output;

typedef struct wg_object_output_desc {
	uint32_t struct_size; /* sizeof(wg_object_output_desc) */
	int32_t device; /* WG_DEVICE_* */
	int32_t silent; /* 1: write silence to the device (tests) */
	double null_rate; /* null device: its rate (0: 48000) */
	int32_t null_period; /* frames per period (0: 480) */
	int32_t null_realtime; /* 1: paced like a device; 0: as fast as it runs */
	int32_t null_objects; /* the dynamic objects it offers (0: 16) */
	double capture_seconds; /* null device: keep this much in memory */
} wg_object_output_desc;

/* Opens and starts the device; the scene must outlive it. NULL with the
 * reason (e.g. spatial audio turned off in Windows) in r_error. */
WG_API wg_object_output *wg_object_output_open(wg_scene *scene, const wg_object_output_desc *desc, wg_text *r_error);
WG_API void wg_object_output_close(wg_object_output *output);
/* {"kind", "name", "state", "error", "rate", "period", "bed_layout",
 * "native_mask", "max_objects", "available_objects", "active_objects",
 * "periods", "recoveries", "underruns", "cpu_ms_max"} */
WG_API void wg_object_output_info(const wg_object_output *output, wg_text *r_json);
/* Without opening a stream: is the device there, with what format, native
 * channels and object count (same JSON). 1 when available. */
WG_API int32_t wg_object_output_probe(int32_t device, wg_text *r_json);
/* Null device: writes what it captured as ADM BWF. */
WG_API int32_t wg_object_output_export_adm(const wg_object_output *output, const char *path, wg_text *r_result);

/* ------------------------------------------------------------------------ */
/* Lite voices, VCAs and allocator hooks (docs: performance.md "Many voices
 * (lite voices)", mixing.md "VCAs", runtime.md "Allocator hooks"). These
 * functions are additions to API version 1.
 *
 * Lite voices: a graph that is a simple clip player (On Play, Random Clip,
 * Random, Play Clip in once mode with clips in memory, a straight chain of
 * Gain, Pan and Filter into the Output) plays through a compact path: about
 * 5 KB per voice instead of 10-12, no per-node calls, and a virtual voice
 * only keeps time. Its output is bit-identical to the full path. It is automatic
 * (every wg_voice of such a graph, players and voice mixers alike); editor
 * inspection (wg_graph_set_inspect) keeps the full path. */

/* Process-wide (tests, A/B): 0 makes new voices take the full path. */
WG_API void wg_lite_voices_set_enabled(int32_t enabled);
WG_API int32_t wg_lite_voices_enabled(void);
/* 1 when the graph's voices are lite (compiles if needed); otherwise 0 with
 * the reason in r_reason (may be NULL), e.g. "node Delay". */
WG_API int32_t wg_graph_lite_info(wg_graph *graph, wg_text *r_reason);
WG_API int32_t wg_voice_is_lite(const wg_voice *voice);
/* Callback lengths: a voice renders the same bits for any callback length,
 * because it never ends a segment at the end of a call (a segment running
 * past it is finished and handed out first by the next call). Inputs and
 * triggers set between calls are picked up at the next segment start. To
 * make them land exactly on the next call's first frame (as an offline
 * render with changes does), call this before the wg_voice_mix that ends
 * right where they apply: that call then ends its last segment exactly. */
WG_API void wg_voice_cut(wg_voice *voice);
/* The same for a frame further ahead, at any callback length: no segment
 * (and so nothing carried) will run across the frame frames_ahead output
 * frames after the last frame wg_voice_mix handed out. End a call exactly
 * there, set the input or fire the trigger, and it lands on that frame.
 * Call it before the segment holding that frame is rendered (any time up to
 * the call before; at most 256 frames are ever carried). One pending cut;
 * a new one replaces it. WG_OK, or WG_ERR_UNAVAILABLE when the frame was
 * already rendered. */
WG_API int32_t wg_voice_cut_at(wg_voice *voice, int64_t frames_ahead);
/* Voices in the mixer on the lite path (main thread). */
WG_API int32_t wg_voice_mixer_lite_count(const wg_voice_mixer *mixer);
/* How much quieter a fully occluded emitter (wg_emitter.occlusion = 1)
 * counts for virtual voices and stealing; scaled by occlusion. Default 18
 * dB (the Propagation node's default loss). The sound itself is the
 * graph's business; this only feeds audibility. Main thread. */
WG_API void wg_voice_mixer_set_occlusion_db(wg_voice_mixer *mixer, float db);
/* Threads that render the mixer's voices (docs/runtime.md "CPU and threads").
 * 1 (the default): the calling audio thread alone. n > 1: n - 1 workers plus
 * the audio thread; each mix call renders voices in parallel and adds them
 * in slot order, so the output is bit-identical to one thread. Voices of a
 * graph whose nodes share random state while rendering (Random Clip, Random,
 * Chance, Cooldown, Clip Sequence, Noise, LFO, Step Sequencer, Impact, pack
 * nodes) render in order on one thread, as one job per graph. 0: one per
 * core but one, at most 8. Calls longer than max_frames, and builds without
 * threads (Web), use one thread. Allocates capacity x max_frames x 8 bytes
 * of voice buffers. Main thread, any time (it waits for a running mix call
 * to finish before freeing the old workers). Returns the threads in use. */
WG_API int32_t wg_voice_mixer_set_threads(wg_voice_mixer *mixer, int32_t threads);

/* VCAs: named level controls over voice categories and host buses. A
 * category's voices get the VCA gain (ramped, with the HDR gain); a bus gets
 * wg_vca_bus_offset_db added by the host. A category or bus in several VCAs
 * gets the sum. Snapshots blend VCA levels like bus volumes (the host blends,
 * then calls wg_vca_set_volume_db). Main thread. */
/* Creates or replaces a VCA. config_json: {"buses": [names], "categories":
 * [names], "volume_db": 0.0, "mute": false} (missing keys: empty / 0 / false).
 * WG_OK, WG_ERR_PARSE, or WG_ERR_FAILED (64 VCAs at most). */
WG_API int32_t wg_vca_set(const char *name, const char *config_json);
WG_API void wg_vca_remove(const char *name);
WG_API void wg_vca_clear(void);
/* Level and mute; WG_OK or WG_ERR_INVALID (no such VCA). */
WG_API int32_t wg_vca_set_volume_db(const char *name, float db);
WG_API float wg_vca_get_volume_db(const char *name);
WG_API int32_t wg_vca_set_mute(const char *name, int32_t mute);
/* What the VCAs add to a bus (dB, 0 when it's in none); r_mute may be NULL. */
WG_API float wg_vca_bus_offset_db(const char *bus, int32_t *r_mute);
/* A category's VCA gain (linear, 1 when it's in none). */
WG_API float wg_vca_category_gain(const char *category);
/* [{"name", "buses", "categories", "volume_db", "mute"}, ...] */
WG_API void wg_vca_list(wg_text *r_json);

/* Allocator hooks (wg_host.alloc / free): every allocation the runtime
 * library makes is tagged with one of these, counted per tag (bytes now,
 * peak, budget) and, with hooks, made by the host. The runtime never
 * allocates on the audio thread and never reallocates in place, so there is
 * no realloc hook. A budget is a report, not a limit: going over counts in
 * over_budget (the allocation still happens; clip and bank loads have their
 * own refusing budgets, wg_memory_set_budget). */
enum {
	WG_ALLOC_GENERAL = 0, /* anything else: runtime tables, registries */
	WG_ALLOC_GRAPHS = 1, /* documents, compiled programs */
	WG_ALLOC_VOICES = 2, /* voices: kernels, buffers, per-voice decoders */
	WG_ALLOC_CLIPS = 3, /* decoded and compressed clips */
	WG_ALLOC_BANKS = 4, /* banks and their tables */
	WG_ALLOC_STREAMING = 5, /* stream buffers and the I/O thread */
	WG_ALLOC_MIXING = 6, /* voice mixers, VCAs, mix helpers */
	WG_ALLOC_MUSIC = 7, /* music documents and voices */
	WG_ALLOC_DIALOGUE = 8, /* dialogue tables and lines */
	WG_ALLOC_TAG_COUNT = 9,
};

typedef struct wg_alloc_stats {
	uint32_t struct_size; /* sizeof(wg_alloc_stats), set by the caller */
	int64_t bytes[WG_ALLOC_TAG_COUNT]; /* live, as asked (headers excluded) */
	int64_t peak[WG_ALLOC_TAG_COUNT];
	uint64_t allocations[WG_ALLOC_TAG_COUNT]; /* made so far */
	int64_t budget[WG_ALLOC_TAG_COUNT]; /* 0: none */
	uint64_t over_budget[WG_ALLOC_TAG_COUNT]; /* allocations that left the tag over its budget */
	int32_t hooked; /* 1: new allocations go through the host's hooks */
	uint64_t hook_allocations;
	uint64_t failures; /* allocations that returned NULL */
} wg_alloc_stats;

/* Any thread. */
WG_API void wg_alloc_stats_get(wg_alloc_stats *r_stats);
WG_API void wg_alloc_set_budget(int32_t tag, int64_t bytes);
/* Peaks back to the live bytes, over_budget counters to 0. */
WG_API void wg_alloc_stats_reset_peaks(void);
WG_API const char *wg_alloc_tag_name(int32_t tag); /* static text: "voices" */

/* ------------------------------------------------------------------------ */
/* Captures and replay (docs: capture.md). These functions are additions to
 * API version 1.
 *
 * A capture is a recorded stretch of a game session as JSON: graph plays,
 * input writes and fires, sounds posted on objects and the objects' and
 * listener's movement, global state and parameter changes, and music
 * commands, each on its output frame, plus the text of every graph and music
 * involved and the global states in force when recording started. Live Link
 * records them in debug games; any host can write one.
 *
 * wg_capture_render replays a capture offline, bit for bit the same wherever
 * it runs (Studio, `wgtool replay`, this function): events land on their
 * exact frame, voices get fixed seeds in start order and render in
 * 512-frame callbacks split at event frames. options_json (may be NULL):
 * {"tail": seconds after the last event (2), "rate": output rate (the
 * capture's), "max_frames": n, "graphs": {res path: .wavegraph text} to
 * render through edited graphs, "from_files": true to load every graph and
 * music from the project instead of the capture, "only": [res paths]}. Writes up to
 * max_frames interleaved stereo frames to out (NULL: render and report
 * only) and returns the frames written (with out NULL: the render's
 * length), or a negative WG_ERR_* code. r_info (may be NULL): {"frames",
 * "rate", "voices", "musics", "events", "applied", "hash" (FNV-1a 64 of the
 * float samples, 16 hex digits), "warnings", "summary", "error"}. Global
 * states are set as the capture says while it renders and put back after.
 * Main thread only. */
WG_API int64_t wg_capture_render(wg_runtime *rt, const char *capture_json, const char *options_json, int64_t max_frames, float *out, wg_text *r_info);

/* ------------------------------------------------------------------------ */
/* MIDI (docs: midi.md). These functions are additions to API version 1.
 *
 * Graphs hear MIDI through their MIDI Note node (note, frequency with pitch
 * bend, velocity, gate, note on/off triggers) and MIDI CC node (a controller,
 * pitch bend or channel pressure as a value), on the exact frame.
 *
 * A wg_midi is a parsed Standard MIDI File (format 0 or 1, .mid or RIFF
 * .rmi). A MIDI player plays one through a pool of voices of an instrument
 * graph (options.polyphony voices, a voice per note, the oldest note stolen
 * past that); controllers and pitch bend reach every voice. Standalone, it
 * follows the file's tempo map (or options.bpm); attached to a music
 * (wg_music_play_midi) one quarter note is one beat of the music, so notes
 * stay locked to the music's tempo, ramps and transitions, and the file
 * loops. Notes land on exact frames; a render is the same bits for every
 * callback size.
 *
 * options_json (may be NULL): {"polyphony": 1-32 (8), "loop": bool (false;
 * true with a music), "loop_beats": n (0: the file rounded up to whole
 * bars), "bpm": n (0: the file's tempo), "channel": 0-16 (0: all),
 * "transpose": semitones, "velocity_scale": x, "follow_music": bool (true),
 * "segment": music segment name (play only in it, restarting at its entry),
 * "cc": {"74": "input name", ...} (controller -> graph float input, scaled
 * to its range, applied at the 64-frame step it falls in)}. */
typedef struct wg_midi wg_midi; /* a parsed MIDI file; refcounted, immutable */
typedef struct wg_midi_player wg_midi_player;

/* NULL with r_error when the data isn't a MIDI file. */
WG_API wg_midi *wg_midi_load(const uint8_t *data, size_t size, wg_text *r_error);
WG_API wg_midi *wg_midi_retain(wg_midi *midi);
WG_API void wg_midi_release(wg_midi *midi);
/* {"format","ppq","tracks","events","notes","bpm","tempo_changes","beats",
 * "seconds","numerator","denominator","lowest_note","highest_note",
 * "channels","track_names"} */
WG_API void wg_midi_info(const wg_midi *midi, wg_text *r_json);
/* Live MIDI (a keyboard, the game): every MIDI node of every voice hears it
 * at its next segment. status 0x80-0xEF. Main thread (one sender). */
WG_API void wg_midi_send(wg_runtime *rt, int32_t status, int32_t data1, int32_t data2);
/* One voice's MIDI nodes only, delay_frames after the voice next mixes.
 * WG_ERR_UNAVAILABLE when the graph has no MIDI node. One sending thread
 * per voice. */
WG_API int32_t wg_voice_midi(wg_voice *voice, int32_t status, int32_t data1, int32_t data2, int64_t delay_frames);
/* midi NULL: a live player (notes from wg_midi_player_send only). */
WG_API wg_midi_player *wg_midi_player_create(wg_graph *instrument, wg_midi *midi, const char *options_json, wg_text *r_error);
WG_API void wg_midi_player_destroy(wg_midi_player *player);
WG_API void wg_midi_player_start(wg_midi_player *player); /* from the top */
WG_API void wg_midi_player_stop(wg_midi_player *player); /* notes off; they ring out */
/* A live note or controller, played at the player's next 64-frame step.
 * One sending thread. */
WG_API int32_t wg_midi_player_send(wg_midi_player *player, int32_t status, int32_t data1, int32_t data2);
/* AUDIO THREAD: renders frames stereo frames into out; returns frames. */
WG_API int32_t wg_midi_player_mix(wg_midi_player *player, float *out, int32_t frames);
/* The song ended (not looping) and every voice rang out. */
WG_API int32_t wg_midi_player_is_finished(const wg_midi_player *player);
/* {"notes_on","notes_played","beat","finished","overflow"} */
WG_API void wg_midi_player_status(const wg_midi_player *player, wg_text *r_json);
/* Offline: plays the file through the instrument into out (512-frame
 * callbacks) until it ends or max_frames. Returns the frames written. */
WG_API int64_t wg_midi_render(wg_graph *instrument, wg_midi *midi, const char *options_json, int64_t max_frames, float *out);
/* A MIDI track on a music: every playback of it (those playing now, from
 * their current beat, and later ones, and wg_music_render) plays the file
 * through the instrument in time with the music. Returns a track id > 0,
 * or 0 with r_error. At most 8 tracks per music. */
WG_API int32_t wg_music_play_midi(wg_music *music, wg_midi *midi, wg_graph *instrument, const char *options_json, wg_text *r_error);
/* track -1: every track. Notes end; they ring out. */
WG_API int32_t wg_music_stop_midi(wg_music *music, int32_t track);

/* ------------------------------------------------------------------------ */
/* Output ports and haptics (docs: ports.md). These functions are additions
 * to API version 1.
 *
 * An Output Port node sends a voice's audio to a named port next to the main
 * output: "haptics" (controller vibration), "controller" (a controller's
 * speaker), "chat_safe" (a mix without licensed music, for streams and
 * voice chat) or any name (16 names per process). */

/* One read of a port's haptics analysis: the loudest envelope of every
 * voice feeding it since the last read. */
typedef struct wg_haptics_frame {
	float strong; /* 0-1: the low band (< 120 Hz), for a large low-frequency motor */
	float weak; /* 0-1: 120 Hz - 1 kHz, for a small high-frequency motor */
	float frequency; /* Hz of the low band (0: unknown) */
	int32_t active; /* 1 when a voice fed the port since the last read */
} wg_haptics_frame;

/* Main thread, once a frame. port NULL: "haptics". WG_ERR_NOT_FOUND
 * before any graph used the port. */
WG_API int32_t wg_haptics_read(wg_runtime *rt, const char *port, wg_haptics_frame *r_frame);
/* The port names in use: ["haptics", ...]. */
WG_API void wg_ports_list(wg_runtime *rt, wg_text *r_json);
/* A voice's Output Port nodes and the audio each rendered: up to frames
 * stereo frames since the last read, oldest first (4096 kept; a slow
 * reader loses the oldest). One reading thread (any). */
WG_API int32_t wg_voice_port_count(const wg_voice *voice);
WG_API void wg_voice_port_name(const wg_voice *voice, int32_t index, wg_text *r_name);
WG_API int32_t wg_voice_port_read(wg_voice *voice, int32_t index, float *out, int32_t frames);

/* ------------------------------------------------------------------------ */
/* Reuse: node presets and graph variants (docs: reuse.md). These functions
 * are additions to API version 1.
 *
 * A node preset is named settings for one node type, as typed JSON:
 * {"name": "Hall", "node_type": "reverb", "properties": {...}}. Factory
 * presets ship with the runtime (the main effect nodes and the physical-model
 * nodes); project presets are .wgpreset files the host keeps under
 * res://wavegraph_presets/<node_type>/ and reads with wg_preset_parse.
 *
 * A variant is a .wavegraph whose "extends" names a parent graph; it stores
 * only overrides (input defaults, node settings and clip sets by node id,
 * removed nodes and wires) plus the nodes, wires and inputs it adds. The
 * runtime resolves it through wg_host.load_graph on first use and again
 * whenever the parent is edited; the graph's document is then the effective
 * one (parent + overrides) and wg_graph_to_text writes the variant back,
 * byte-identical when nothing changed. Cycles, a missing parent and overrides
 * whose parent node is gone are reported in wg_graph_diagnostics.
 * wg_graph_call adds: get_inheritance, is_variant, get_parent_path,
 * get_flattened_text, revert_override(node, key), revert_input_override(input,
 * key), is_overridden(node, key), get_node_origin(node) ("inherited",
 * "added" or ""), apply_preset(node, preset), make_preset(node, name),
 * preset_diff(node, preset). */

/* Factory presets for node_type ("" or NULL: every type): a typed-JSON array. */
WG_API void wg_presets_factory(const char *node_type, wg_text *r_json);
/* A .wgpreset file's text -> the preset (typed JSON). WG_OK, or WG_ERR_PARSE
 * with the reason in r_json (a JSON string). */
WG_API int32_t wg_preset_parse(const char *text, wg_text *r_json);
/* A preset (typed JSON) -> its canonical .wgpreset text (sorted keys, tabs). */
WG_API int32_t wg_preset_format(const char *preset_json, wg_text *r_text);
/* Sets the preset's properties on a node (the others stay). WG_OK,
 * WG_ERR_NOT_FOUND (no such node) or WG_ERR_INVALID (bad preset, other type). */
WG_API int32_t wg_graph_apply_preset(wg_graph *graph, int32_t node, const char *preset_json);
/* {extends, parent, resolved, chain, overrides, added_nodes, added_inputs,
 * inherited_nodes, overridden_nodes, diagnostics} as typed JSON; {} when the
 * graph isn't a variant. */
WG_API void wg_graph_inheritance(wg_graph *graph, wg_text *r_json);
/* The graph's effective document as plain .wavegraph text (a variant with its
 * parents flattened in). WG_ERR_UNAVAILABLE while a variant can't resolve. */
WG_API int32_t wg_graph_flattened_text(wg_graph *graph, wg_text *r_text);
/* The text of a new variant of parent, which is saved at parent_path, with
 * no overrides yet. */
WG_API int32_t wg_graph_variant_text(wg_graph *parent, const char *parent_path, wg_text *r_text);

/* ------------------------------------------------------------------------ */
/* Accessibility: mono fold, balance and hearing profiles (docs:
 * accessibility.md, mixing.md "Accessibility"). These functions are
 * additions to API version 1.
 *
 * A wg_accessibility is a stereo output stage for the master (or any bus):
 * - mono fold: L and R summed with a level-preserving law (mono_law_db -3:
 *   power, the default; -6: amplitude) into both channels, blended by mono
 *   (0-1), so a player with one ear or one speaker hears everything;
 * - balance (-1 left only .. +1 right only) for single-sided hearing loss:
 *   the other side is attenuated, nothing is boosted;
 * - a four-band EQ (low shelf, two peaks, high shelf), a soft-knee
 *   compressor and a safety limiter (instant attack, 80 ms release);
 * - a meter on its input: L/R correlation and the level change the fold
 *   makes (negative: content that cancels in mono).
 * The built-in hearing profiles (WG_A11Y_*) are parameter sets; a host
 * blends them like snapshots (wg_accessibility_blend: layers lowest
 * priority first, each interpolating toward its profile by its weight) and
 * hands the result to the stage with wg_accessibility_set, which ramps to it
 * on the audio thread (raised cosine, filters recomputed every 32 frames,
 * gains per sample): switching never clicks. The category half of a profile
 * (dialogue up, the rest down) goes through the voice registry:
 * wg_accessibility_apply_categories, every frame while it fades. A stage
 * whose parameters are neutral passes audio through bit for bit. */

enum {
	WG_A11Y_OFF = 0,
	WG_A11Y_MILD_HF_LOSS = 1, /* "mild_hf_loss" */
	WG_A11Y_MODERATE_HF_LOSS = 2, /* "moderate_hf_loss" */
	WG_A11Y_LOW_FREQUENCY_LOSS = 3, /* "low_frequency_loss" */
	WG_A11Y_TINNITUS = 4, /* "tinnitus": reduced 3-8 kHz harshness */
	WG_A11Y_DIALOGUE_CLARITY = 5, /* "dialogue_clarity" */
	WG_A11Y_NIGHT_MODE = 6, /* "night_mode": reduced dynamics */
	WG_A11Y_PROFILE_COUNT = 7,
};

typedef struct wg_accessibility wg_accessibility;

/* Every parameter of the stage (wg_accessibility_default_params: neutral). */
typedef struct wg_accessibility_params {
	uint32_t struct_size; /* sizeof(wg_accessibility_params) */
	float low_shelf_hz, low_shelf_db;
	float peak1_hz, peak1_db, peak1_q;
	float peak2_hz, peak2_db, peak2_q;
	float high_shelf_hz, high_shelf_db; /* 0 dB bands are bypassed */
	float comp_threshold_db, comp_ratio, comp_attack_ms, comp_release_ms, comp_makeup_db; /* ratio 1: off */
	float limiter; /* 0 off .. 1 on */
	float limiter_ceiling_db;
	float dialogue_db, others_db; /* category levels (wg_accessibility_apply_categories) */
	float mono; /* 0 stereo .. 1 folded to mono */
	float mono_law_db; /* -3 (default) .. -6 */
	float balance; /* -1 .. +1 */
} wg_accessibility_params;

typedef struct wg_accessibility_meter {
	uint32_t struct_size; /* sizeof(wg_accessibility_meter) */
	float correlation; /* input L/R, -1..1 over ~300 ms; 0 in silence */
	float fold_db; /* mono power vs stereo power at the law in use; < 0: cancels */
	float input_db; /* input RMS over ~300 ms */
	float input_peak_db; /* since the previous read */
	float output_peak_db;
	float gain_reduction_db; /* compressor + limiter now, <= 0 */
	float transition; /* 0..1 progress of the parameter ramp */
} wg_accessibility_meter;

WG_API int32_t wg_accessibility_profile_count(void);
/* Static id ("mild_hf_loss") and display name; NULL when out of range. */
WG_API const char *wg_accessibility_profile_id(int32_t profile);
WG_API const char *wg_accessibility_profile_name(int32_t profile);
/* By id or display name, any case ("none" is off); -1 when unknown. */
WG_API int32_t wg_accessibility_profile_find(const char *id);
/* [{"id","name","description","params":{...}}, ...] */
WG_API void wg_accessibility_profiles(wg_text *r_json);
WG_API void wg_accessibility_default_params(wg_accessibility_params *r_params);
/* A profile at amount (0-1), keeping base's mono, law and balance (base
 * NULL: neutral). */
WG_API int32_t wg_accessibility_profile_params(int32_t profile, float amount, const wg_accessibility_params *base, wg_accessibility_params *r_params);
/* The snapshot model over profiles (see above). base NULL: neutral. */
WG_API int32_t wg_accessibility_blend(const wg_accessibility_params *base, const int32_t *profiles, const float *weights, int32_t count, wg_accessibility_params *r_params);
/* The EQ's response at hz (dB) for a sample rate. */
WG_API float wg_accessibility_response_db(const wg_accessibility_params *params, double rate, float hz);

/* Main thread. */
WG_API wg_accessibility *wg_accessibility_create(double rate);
WG_API void wg_accessibility_destroy(wg_accessibility *stage);
/* Clears filter and dynamics state at the next process (parameters jump). */
WG_API void wg_accessibility_reset(wg_accessibility *stage);
/* One writer thread (not the audio thread); lock-free. ramp_ms 0: jump. */
WG_API int32_t wg_accessibility_set(wg_accessibility *stage, const wg_accessibility_params *params, float ramp_ms);
WG_API int32_t wg_accessibility_get(const wg_accessibility *stage, wg_accessibility_params *r_params);
/* AUDIO THREAD. Interleaved stereo, in place. Returns frames. */
WG_API int32_t wg_accessibility_process(wg_accessibility *stage, float *stereo, int32_t frames);
/* Any thread. */
WG_API int32_t wg_accessibility_meter_get(wg_accessibility *stage, wg_accessibility_meter *r_meter);

/* Category levels (process-wide, main thread): names_json is a JSON array
 * of the categories that count as dialogue (default ["dialogue"]). */
WG_API int32_t wg_accessibility_set_dialogue_categories(const char *names_json);
WG_API void wg_accessibility_dialogue_categories(wg_text *r_json);
/* Dialogue categories get dialogue_db, every other category (and voices
 * without one) others_db; each voice ramps the change across a callback. */
WG_API void wg_accessibility_apply_categories(float dialogue_db, float others_db);
WG_API float wg_accessibility_category_gain_db(const char *category);
WG_API void wg_accessibility_clear_categories(void);

/* ------------------------------------------------------------------------ */
/* Every exported function, for hosts that load the library at run time:
 *   #define X(ret, name, args) ret (*name) args;
 *   struct { WG_API_FUNCTIONS(X) } api;
 * and resolve each name with GetProcAddress / dlsym. */
#define WG_API_FUNCTIONS(X) \
	X(wg_binaural *, wg_binaural_create, (double)) \
	X(void, wg_binaural_destroy, (wg_binaural *)) \
	X(void, wg_binaural_reset, (wg_binaural *)) \
	X(int32_t, wg_binaural_latency, (const wg_binaural *)) \
	X(int32_t, wg_binaural_process, (wg_binaural *, const float *, int32_t, int32_t, const wg_binaural_params *, float *, int32_t)) \
	X(int32_t, wg_voice_mix_binaural, (wg_voice *, float *, int32_t, float, const wg_binaural_params *, wg_binaural *)) \
	X(void, wg_hrtf_info, (wg_text *)) \
	X(int32_t, wg_ambi_channels, (int32_t)) \
	X(int32_t, wg_ambi_encode_gains, (int32_t, float, float, float *, int32_t)) \
	X(int32_t, wg_ambi_encode, (const float *, int32_t, int32_t, float, float, float, float, wg_ambi_encoder *, float *)) \
	X(int32_t, wg_ambi_rotation, (int32_t, float, float, float, float *, int32_t)) \
	X(int32_t, wg_ambi_rotation_basis, (int32_t, const float (*)[3], float *, int32_t)) \
	X(int32_t, wg_ambi_decoder_matrix, (int32_t, int32_t, float *, int32_t)) \
	X(wg_ambi_clip *, wg_ambix_load, (const char *, double, wg_text *)) \
	X(wg_ambi_clip *, wg_ambix_from_samples, (const float *, int64_t, int32_t, double, double, wg_text *)) \
	X(void, wg_ambi_clip_release, (wg_ambi_clip *)) \
	X(int32_t, wg_ambi_clip_info, (const wg_ambi_clip *, int32_t *, int64_t *, double *)) \
	X(wg_ambi_bed *, wg_ambi_bed_create, (int32_t, int32_t, double)) \
	X(void, wg_ambi_bed_destroy, (wg_ambi_bed *)) \
	X(int32_t, wg_ambi_bed_out_channels, (const wg_ambi_bed *)) \
	X(int32_t, wg_ambi_bed_set_rotation, (wg_ambi_bed *, float, float, float)) \
	X(int32_t, wg_ambi_bed_set_listener, (wg_ambi_bed *, const float (*)[3])) \
	X(void, wg_ambi_bed_set_gain, (wg_ambi_bed *, float)) \
	X(int32_t, wg_ambi_bed_set_clip, (wg_ambi_bed *, wg_ambi_clip *, int32_t)) \
	X(int32_t, wg_ambi_bed_process, (wg_ambi_bed *, const float *, int32_t, float *)) \
	X(int32_t, wg_ambi_bed_play, (wg_ambi_bed *, float *, int32_t)) \
	X(wg_scene *, wg_scene_create, (const wg_scene_desc *)) \
	X(void, wg_scene_destroy, (wg_scene *)) \
	X(int32_t, wg_scene_add_voice, (wg_scene *, wg_voice *, int32_t)) \
	X(int32_t, wg_scene_add_source, (wg_scene *, int32_t, wg_render_fn, void *)) \
	X(int32_t, wg_scene_set, (wg_scene *, int32_t, const wg_object_params *)) \
	X(int32_t, wg_scene_remove, (wg_scene *, int32_t)) \
	X(int32_t, wg_scene_collect, (wg_scene *, int32_t *, int32_t)) \
	X(void, wg_scene_set_budget, (wg_scene *, int32_t)) \
	X(int32_t, wg_scene_is_object, (const wg_scene *, int32_t)) \
	X(int32_t, wg_scene_render, (wg_scene *, int32_t)) \
	X(int32_t, wg_scene_render_to, (wg_scene *, int32_t, int32_t, float *)) \
	X(const float *, wg_scene_bed, (const wg_scene *, int32_t *)) \
	X(int32_t, wg_scene_slot_count, (const wg_scene *)) \
	X(int32_t, wg_scene_slot, (const wg_scene *, int32_t, wg_object_slot *)) \
	X(void, wg_scene_stats, (const wg_scene *, wg_text *)) \
	X(int32_t, wg_scene_export_adm, (wg_scene *, double, const char *, int32_t, wg_text *)) \
	X(int32_t, wg_adm_inspect, (const char *, wg_text *)) \
	X(wg_object_output *, wg_object_output_open, (wg_scene *, const wg_object_output_desc *, wg_text *)) \
	X(void, wg_object_output_close, (wg_object_output *)) \
	X(void, wg_object_output_info, (const wg_object_output *, wg_text *)) \
	X(int32_t, wg_object_output_probe, (int32_t, wg_text *)) \
	X(int32_t, wg_object_output_export_adm, (const wg_object_output *, const char *, wg_text *)) \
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
	X(int32_t, wg_music_set_tempo, (wg_music *, double, double)) \
	X(int32_t, wg_music_set_tempo_mode, (wg_music *, int32_t)) \
	X(int32_t, wg_music_voice_set_tempo, (wg_music_voice *, double, double)) \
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
	X(void, wg_lite_voices_set_enabled, (int32_t)) \
	X(int32_t, wg_lite_voices_enabled, (void)) \
	X(int32_t, wg_graph_lite_info, (wg_graph *, wg_text *)) \
	X(int32_t, wg_voice_is_lite, (const wg_voice *)) \
	X(void, wg_voice_cut, (wg_voice *)) \
	X(int32_t, wg_voice_cut_at, (wg_voice *, int64_t)) \
	X(int32_t, wg_voice_mixer_lite_count, (const wg_voice_mixer *)) \
	X(void, wg_voice_mixer_set_occlusion_db, (wg_voice_mixer *, float)) \
	X(int32_t, wg_voice_mixer_set_threads, (wg_voice_mixer *, int32_t)) \
	X(int32_t, wg_vca_set, (const char *, const char *)) \
	X(void, wg_vca_remove, (const char *)) \
	X(void, wg_vca_clear, (void)) \
	X(int32_t, wg_vca_set_volume_db, (const char *, float)) \
	X(float, wg_vca_get_volume_db, (const char *)) \
	X(int32_t, wg_vca_set_mute, (const char *, int32_t)) \
	X(float, wg_vca_bus_offset_db, (const char *, int32_t *)) \
	X(float, wg_vca_category_gain, (const char *)) \
	X(void, wg_vca_list, (wg_text *)) \
	X(int32_t, wg_accessibility_profile_count, (void)) \
	X(const char *, wg_accessibility_profile_id, (int32_t)) \
	X(const char *, wg_accessibility_profile_name, (int32_t)) \
	X(int32_t, wg_accessibility_profile_find, (const char *)) \
	X(void, wg_accessibility_profiles, (wg_text *)) \
	X(void, wg_accessibility_default_params, (wg_accessibility_params *)) \
	X(int32_t, wg_accessibility_profile_params, (int32_t, float, const wg_accessibility_params *, wg_accessibility_params *)) \
	X(int32_t, wg_accessibility_blend, (const wg_accessibility_params *, const int32_t *, const float *, int32_t, wg_accessibility_params *)) \
	X(float, wg_accessibility_response_db, (const wg_accessibility_params *, double, float)) \
	X(wg_accessibility *, wg_accessibility_create, (double)) \
	X(void, wg_accessibility_destroy, (wg_accessibility *)) \
	X(void, wg_accessibility_reset, (wg_accessibility *)) \
	X(int32_t, wg_accessibility_set, (wg_accessibility *, const wg_accessibility_params *, float)) \
	X(int32_t, wg_accessibility_get, (const wg_accessibility *, wg_accessibility_params *)) \
	X(int32_t, wg_accessibility_process, (wg_accessibility *, float *, int32_t)) \
	X(int32_t, wg_accessibility_meter_get, (wg_accessibility *, wg_accessibility_meter *)) \
	X(int32_t, wg_accessibility_set_dialogue_categories, (const char *)) \
	X(void, wg_accessibility_dialogue_categories, (wg_text *)) \
	X(void, wg_accessibility_apply_categories, (float, float)) \
	X(float, wg_accessibility_category_gain_db, (const char *)) \
	X(void, wg_accessibility_clear_categories, (void)) \
	X(void, wg_alloc_stats_get, (wg_alloc_stats *)) \
	X(void, wg_alloc_set_budget, (int32_t, int64_t)) \
	X(void, wg_alloc_stats_reset_peaks, (void)) \
	X(const char *, wg_alloc_tag_name, (int32_t)) \
	X(int32_t, wg_stream_configure, (int32_t, int32_t)) \
	X(void, wg_stream_shutdown, (void)) \
	X(int32_t, wg_clip_attach_visemes, (wg_clip *, const char *, const void *, size_t, wg_text *)) \
	X(int32_t, wg_clip_has_visemes, (const wg_clip *)) \
	X(int32_t, wg_voice_get_visemes, (const wg_voice *, double, wg_visemes *)) \
	X(int32_t, wg_visemes_map, (const wg_visemes *, int32_t, float *, int32_t)) \
	X(int32_t, wg_viseme_set_size, (int32_t)) \
	X(const char *, wg_viseme_name, (int32_t, int32_t)) \
	X(int32_t, wg_lipsync_analyze, (const float *, int64_t, int32_t, double, const char *, const void *, size_t, wg_text *)) \
	X(wg_bank *, wg_bank_load_io, (wg_runtime *, const wg_bank_io *, const char *, wg_text *)) \
	X(void, wg_bank_describe, (const wg_bank *, wg_text *)) \
	X(int32_t, wg_bank_describe_file, (const char *, wg_text *)) \
	X(int32_t, wg_bank_describe_io, (const wg_bank_io *, wg_text *)) \
	X(int32_t, wg_bank_unload, (wg_bank *, wg_text *)) \
	X(void, wg_bank_list, (wg_runtime *, wg_text *)) \
	X(wg_graph *, wg_bank_find_graph, (wg_runtime *, const char *, void *)) \
	X(int32_t, wg_states_load, (wg_runtime *, const char *, int32_t, wg_text *)) \
	X(void, wg_states_save, (wg_runtime *, wg_text *)) \
	X(void, wg_states_reset, (wg_runtime *)) \
	X(void, wg_states_snapshot, (wg_runtime *, wg_text *)) \
	X(uint64_t, wg_states_changes, (wg_runtime *)) \
	X(int32_t, wg_state_set, (wg_runtime *, const char *, const char *, int32_t *)) \
	X(int32_t, wg_state_get, (wg_runtime *, const char *, wg_text *)) \
	X(int32_t, wg_global_param_set, (wg_runtime *, const char *, double)) \
	X(double, wg_global_param_get, (wg_runtime *, const char *, int32_t *)) \
	X(int32_t, wg_voice_get_status, (const wg_voice *, wg_voice_status *)) \
	X(const char *, wg_voice_state_name, (int32_t)) \
	X(const char *, wg_voice_reason_name, (int32_t)) \
	X(wg_dialogue *, wg_dialogue_create, (wg_runtime *)) \
	X(void, wg_dialogue_release, (wg_dialogue *)) \
	X(int32_t, wg_dialogue_load_text, (wg_dialogue *, const char *, wg_text *)) \
	X(void, wg_dialogue_to_text, (const wg_dialogue *, wg_text *)) \
	X(int32_t, wg_dialogue_set_language, (wg_dialogue *, const char *)) \
	X(void, wg_dialogue_get_language, (const wg_dialogue *, wg_text *)) \
	X(int32_t, wg_dialogue_resolve, (wg_dialogue *, const char *, wg_text *)) \
	X(wg_graph *, wg_dialogue_line_graph, (wg_dialogue *, const char *, void *, wg_text *)) \
	X(int32_t, wg_dialogue_load_bank, (wg_dialogue *, const char *, wg_text *)) \
	X(int32_t, wg_dialogue_unload_banks, (wg_dialogue *, const char *)) \
	X(int32_t, wg_dialogue_set_media, (wg_dialogue *, const char *, const char *, const char *)) \
	X(int32_t, wg_dialogue_set_media_clip, (wg_dialogue *, const char *, const char *, wg_clip *)) \
	X(int32_t, wg_dialogue_call, (wg_dialogue *, const char *, const char *, wg_text *)) \
	X(wg_voice_mixer *, wg_voice_mixer_create, (int32_t, int32_t)) \
	X(void, wg_voice_mixer_destroy, (wg_voice_mixer *)) \
	X(int32_t, wg_voice_mixer_add, (wg_voice_mixer *, wg_voice *, const wg_listener *, const wg_emitter *)) \
	X(void, wg_voice_mixer_update, (wg_voice_mixer *, const wg_listener *, const wg_emitter *, int32_t)) \
	X(void, wg_voice_mixer_stop, (wg_voice_mixer *, int32_t, double)) \
	X(int32_t, wg_voice_mixer_collect, (wg_voice_mixer *, int32_t *, int32_t)) \
	X(int32_t, wg_voice_mixer_mix, (wg_voice_mixer *, float *, int32_t, float)) \
	X(void, wg_voice_mixer_gains, (const wg_voice_mixer *, int32_t, float *, float *)) \
	X(void, wg_voice_mixer_stats_get, (const wg_voice_mixer *, wg_voice_mixer_stats *)) \
	X(int64_t, wg_voice_trace_id, (const wg_voice *)) \
	X(int32_t, wg_layout_channels, (int32_t)) \
	X(int32_t, wg_layout_speaker, (int32_t, int32_t, wg_speaker *)) \
	X(int32_t, wg_pan_gains, (int32_t, float, float, float, float *, int32_t)) \
	X(int32_t, wg_downmix_matrix, (int32_t, int32_t, float *, int32_t)) \
	X(int32_t, wg_downmix, (int32_t, int32_t, const float *, float *, int32_t)) \
	X(void, wg_pan_state_reset, (wg_pan_state *)) \
	X(int32_t, wg_pan_mix, (const float *, int32_t, int32_t, const wg_pan *, wg_pan_state *, float *)) \
	X(int32_t, wg_voice_mix_multi, (wg_voice *, float *, int32_t, float, int32_t, const wg_pan *, wg_pan_state *)) \
	X(void, wg_diffraction_model, (float, float *, float *)) \
	X(int32_t, wg_propagation_solve, (const wg_portal *, int32_t, int32_t, const float *, int32_t, const float *, int32_t, wg_propagation_path *)) \
	X(int32_t, wg_reflections_image_source, (const wg_acoustic_box *, const float *, const float *, const float (*)[3], float, wg_reflection_tap *, int32_t)) \
	X(int32_t, wg_reflections_acquire, (void)) \
	X(void, wg_reflections_release, (int32_t)) \
	X(int32_t, wg_reflections_set, (int32_t, const wg_reflection_tap *, int32_t)) \
	X(void, wg_resource_root_set, (const char *)) \
	X(void, wg_resource_root_get, (wg_text *)) \
	X(void, wg_resource_resolve, (const char *, wg_text *)) \
	X(wg_clip *, wg_clip_load_file, (const char *, double, wg_text *, int32_t *)) \
	X(int32_t, wg_runtime_threads, (void)) \
	X(int32_t, wg_stream_pump, (void)) \
	X(const char *, wg_platform_string, (void)) \
	X(int64_t, wg_capture_render, (wg_runtime *, const char *, const char *, int64_t, float *, wg_text *)) \
	X(wg_midi *, wg_midi_load, (const uint8_t *, size_t, wg_text *)) \
	X(wg_midi *, wg_midi_retain, (wg_midi *)) \
	X(void, wg_midi_release, (wg_midi *)) \
	X(void, wg_midi_info, (const wg_midi *, wg_text *)) \
	X(void, wg_midi_send, (wg_runtime *, int32_t, int32_t, int32_t)) \
	X(int32_t, wg_voice_midi, (wg_voice *, int32_t, int32_t, int32_t, int64_t)) \
	X(wg_midi_player *, wg_midi_player_create, (wg_graph *, wg_midi *, const char *, wg_text *)) \
	X(void, wg_midi_player_destroy, (wg_midi_player *)) \
	X(void, wg_midi_player_start, (wg_midi_player *)) \
	X(void, wg_midi_player_stop, (wg_midi_player *)) \
	X(int32_t, wg_midi_player_send, (wg_midi_player *, int32_t, int32_t, int32_t)) \
	X(int32_t, wg_midi_player_mix, (wg_midi_player *, float *, int32_t)) \
	X(int32_t, wg_midi_player_is_finished, (const wg_midi_player *)) \
	X(void, wg_midi_player_status, (const wg_midi_player *, wg_text *)) \
	X(int64_t, wg_midi_render, (wg_graph *, wg_midi *, const char *, int64_t, float *)) \
	X(int32_t, wg_music_play_midi, (wg_music *, wg_midi *, wg_graph *, const char *, wg_text *)) \
	X(int32_t, wg_music_stop_midi, (wg_music *, int32_t)) \
	X(int32_t, wg_haptics_read, (wg_runtime *, const char *, wg_haptics_frame *)) \
	X(void, wg_ports_list, (wg_runtime *, wg_text *)) \
	X(int32_t, wg_voice_port_count, (const wg_voice *)) \
	X(void, wg_voice_port_name, (const wg_voice *, int32_t, wg_text *)) \
	X(int32_t, wg_voice_port_read, (wg_voice *, int32_t, float *, int32_t)) \
	X(void, wg_presets_factory, (const char *, wg_text *)) \
	X(int32_t, wg_preset_parse, (const char *, wg_text *)) \
	X(int32_t, wg_preset_format, (const char *, wg_text *)) \
	X(int32_t, wg_graph_apply_preset, (wg_graph *, int32_t, const char *)) \
	X(void, wg_graph_inheritance, (wg_graph *, wg_text *)) \
	X(int32_t, wg_graph_flattened_text, (wg_graph *, wg_text *)) \
	X(int32_t, wg_graph_variant_text, (wg_graph *, const char *, wg_text *))

#ifdef __cplusplus
}
#endif

#endif /* WAVEGRAPH_WG_H */
