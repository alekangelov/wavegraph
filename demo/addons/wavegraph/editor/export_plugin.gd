# SPDX-License-Identifier: Apache-2.0
@tool
extends EditorExportPlugin
## Samples referenced from outside the project go into the exported game.
##
## WaveGraph Studio's Samples panel lets graphs, music and dialogue tables name
## a clip by its absolute path while you work, so trying sounds from a library
## never fills the project. A game can't reach those paths, so on export every
## .wavegraph, .wavemusic and .wgdialogue is checked: each absolute clip path
## becomes res://wavegraph_samples/<id>/<file name> inside the exported copy,
## and the file (with its .wgvisemes lip-sync sidecar) is packed there. The
## project's own files don't change. The runtime decodes these raw files
## itself (WAV, Ogg Vorbis, MP3); FLAC needs importing, so it's reported.
##
## WaveGraph Studio's Build > Collect Samples into Project copies them into the
## project for good instead (then Godot imports them like any audio).

const DOCUMENTS := ["wavegraph", "wavemusic", "wgdialogue"]
const PACKED_ROOT := "res://wavegraph_samples/"
const SIDECAR := ".wgvisemes"

var _packed := {} # absolute source -> res:// destination (this export)
var _missing := PackedStringArray()


func _get_name() -> String:
	return "WaveGraph samples outside the project"


func _export_begin(_features: PackedStringArray, _is_debug: bool, _path: String, _flags: int) -> void:
	_packed.clear()
	_missing.clear()


func _export_end() -> void:
	if not _packed.is_empty():
		print("WaveGraph: packed %d sample%s from outside the project into the export." % [_packed.size(), "" if _packed.size() == 1 else "s"])
	for m in _missing:
		push_warning("WaveGraph: %s" % m)


func _export_file(path: String, _type: String, _features: PackedStringArray) -> void:
	if not DOCUMENTS.has(path.get_extension().to_lower()):
		return
	var text := FileAccess.get_file_as_string(path)
	var found := external_paths(text)
	if found.is_empty():
		return
	var map := {}
	for src in found:
		var file := normalized(src)
		if not FileAccess.file_exists(file):
			_missing.append("%s names %s, which doesn't exist: it will be missing in the game." % [path, file])
			continue
		if file.get_extension().to_lower() == "flac":
			_missing.append("%s uses %s from outside the project: FLAC can't be decoded in the game. Collect it into the project (WaveGraph Studio: Build > Collect Samples into Project) so Godot imports it." % [path, file])
			continue
		var dest: String = _packed.get(file, "")
		if dest == "":
			dest = destination(file)
			_packed[file] = dest
			add_file(dest, FileAccess.get_file_as_bytes(file), false)
			if FileAccess.file_exists(file + SIDECAR):
				add_file(dest + SIDECAR, FileAccess.get_file_as_bytes(file + SIDECAR), false)
		map[src] = dest
	if map.is_empty():
		return
	skip()
	add_file(path, rewrite(text, map).to_utf8_buffer(), false)


## Absolute audio paths quoted in a document's JSON text, as written (escapes kept).
static func external_paths(text: String) -> PackedStringArray:
	var re := RegEx.create_from_string("\"((?:[A-Za-z]:(?:/|\\\\\\\\)|/)[^\"\\n]*\\.(?:wav|ogg|mp3|flac))\"")
	var out := PackedStringArray()
	for m in re.search_all(text):
		var p := m.get_string(1)
		if not out.has(p):
			out.append(p)
	return out


## A path as written in JSON ("C:\\Samples\\kick.wav" or "C:/Samples/kick.wav") as a file path.
static func normalized(written: String) -> String:
	return written.replace("\\\\", "/").replace("\\", "/")


## Where a file goes in the game: one folder per source file (a short hash of its
## full path), so two libraries' kick.wav never collide and a re-export lands the same.
static func destination(file: String) -> String:
	var id := normalized(file).to_lower().sha1_text().substr(0, 10)
	return PACKED_ROOT + id + "/" + file.get_file()


## The document with each quoted source replaced by its destination.
static func rewrite(text: String, map: Dictionary) -> String:
	var out := text
	for src in map:
		out = out.replace("\"" + str(src) + "\"", "\"" + str(map[src]) + "\"")
	return out
