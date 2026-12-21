// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — dialogue: voice lines by id, languages, subtitles.
//
// The WaveGraphDialogue singleton holds the project's dialogue table
// (.wgdialogue, made in WaveGraph Studio or by hand), the current language
// and the per-language banks. post("guard_042", node) asks the runtime for
// the line's graph in the current language (late-bound media, then a loaded
// bank, then the table's file, down the fallback chain, or a placeholder
// while the take is missing) and plays it on a player under node:
// AudioStreamPlayer3D for a Node3D, 2D for a Node2D, else a plain one.
// Signals: line_started(id, text), subtitle(text, duration) at each cue,
// line_finished(id); WaveGraphCaptions also gets the text through the line
// graph's Caption node. WaveGraph.post_dialogue(id, node) is the same call.

#pragma once

#include "runtime_api.h"

#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/core/object_id.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <cstdint>
#include <map>

namespace godot {

class WaveGraphDialogue : public Object {
	GDCLASS(WaveGraphDialogue, Object)

	static WaveGraphDialogue *singleton;

	wg_dialogue *handle = nullptr;
	String table_path;
	bool table_tried = false; // the project setting's table was looked for
	String bank_pattern; // "res://dialogue/dialogue-{language}.wgbank": loaded per language
	String bus = "Master";
	int64_t next_handle = 1;

	struct Playing {
		String id;
		ObjectID player;
		bool owned = true; // the player was made here (freed when the line ends)
		Array cues; // [{time, text}]
		int32_t next_cue = 0;
		double duration = 0.0;
		Dictionary info;
		String conversation; // "" when posted on its own
	};
	std::map<int64_t, Playing> playing;

	struct Conversation {
		String id;
		String node; // the conversation node now playing
		Dictionary speakers; // speaker id -> Node
		Dictionary variables;
		ObjectID fallback; // a node for speakers without one
		int64_t line = 0; // the playing line's handle
	};
	std::map<int64_t, Conversation> conversations;
	bool hooked = false;

	bool ensure_table();
	void ensure_hooked();
	void process_frame();
	void on_player_finished(int64_t p_handle);
	void end_line(int64_t p_handle, bool p_emit);
	void sync_banks();
	int64_t start_line(const String &p_id, Object *p_node, const String &p_conversation, Dictionary &r_info);
	void conversation_advance(int64_t p_conversation);

protected:
	static void _bind_methods();

public:
	static WaveGraphDialogue *get_singleton() { return singleton; }
	static void create_singleton();
	static void free_singleton();
	~WaveGraphDialogue();

	// The table (a .wgdialogue file). Without a call, the project setting
	// wavegraph/dialogue/table loads on first use.
	Error load_table(const String &p_path);
	Error load_table_text(const String &p_text);
	String get_table_path() const { return table_path; }
	bool has_line(const String &p_id);
	PackedStringArray get_line_ids();
	Dictionary get_line(const String &p_id);
	// Any table method (typed JSON; see wg.h and docs/dialogue.md).
	Variant call_table(const String &p_method, const Array &p_args = Array());

	// Languages.
	Error set_language(const String &p_language);
	String get_language();
	PackedStringArray get_language_chain();
	PackedStringArray get_languages();
	void set_bank_pattern(const String &p_pattern);
	String get_bank_pattern() const { return bank_pattern; }
	Dictionary load_bank(const String &p_path);
	int32_t unload_banks(const String &p_language_or_path = String());
	Array get_banks();

	// Late-bound media: a file not known at build time (user://, res:// or an
	// OS path; WAV, Ogg Vorbis, MP3, FLAC) or any AudioStream (TTS output).
	Error set_media(const String &p_id, const String &p_language, const String &p_path);
	Error set_media_stream(const String &p_id, const String &p_language, const Ref<AudioStream> &p_stream);
	void clear_media(const String &p_id, const String &p_language);

	// What a line plays in the current language, without loading audio.
	Dictionary resolve(const String &p_id);

	// Plays a line on p_node (null: unpositioned). Returns a handle (0 when
	// the id is unknown or nothing can play).
	int64_t post(const String &p_id, Object *p_node = nullptr);
	void stop(int64_t p_handle);
	void stop_all();
	bool is_playing(int64_t p_handle) const;
	// The line's WaveGraphPlayback (lip sync: get_visemes()), or null.
	Ref<AudioStreamPlayback> get_playback(int64_t p_handle) const;
	Object *get_player(int64_t p_handle) const;
	Dictionary get_line_info(int64_t p_handle) const;
	void set_bus(const String &p_bus);
	String get_bus() const { return bus; }

	// Conversations: plays the lines of a conversation one after another, each
	// on its speaker's node (p_speakers: {speaker id: Node}; others on
	// p_fallback), branching on the variables. Returns a handle.
	int64_t play_conversation(const String &p_id, const Dictionary &p_speakers = Dictionary(), Object *p_fallback = nullptr);
	void stop_conversation(int64_t p_handle);
	bool is_conversation_playing(int64_t p_handle) const;
	void set_variable(const String &p_name, const Variant &p_value);
	Variant get_variable(const String &p_name);
	Dictionary next_line(const String &p_conversation, const String &p_from);
};

} // namespace godot
