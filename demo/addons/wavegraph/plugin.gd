# SPDX-License-Identifier: Apache-2.0
@tool
extends EditorPlugin
## WaveGraph in the Godot editor. Sounds and music are authored in WaveGraph
## Studio; this plugin opens them there (double-click a .wavegraph or
## .wavemusic file, the inspector's button, or Project > Tools), shows a
## read-only summary in the inspector and keeps decoded clips fresh after a
## reimport. Exports pack samples referenced from outside the project
## (editor/export_plugin.gd).

const MENU_ITEM := "Open in WaveGraph Studio"
const STUDIO_MISSING := "WaveGraph Studio wasn't found.\n\nInstall it, or set its path in Editor Settings > WaveGraph > Studio > Path (or the WAVEGRAPH_STUDIO environment variable)."

var _inspector: EditorInspectorPlugin
var _export: EditorExportPlugin
var _dialog: AcceptDialog
var _last_open := {} # path -> msec: one double-click opens Studio once


func _enter_tree() -> void:
	WGStudio.register_setting(EditorInterface.get_editor_settings())
	_inspector = preload("editor/inspector.gd").new()
	_inspector.open_requested.connect(open_in_studio)
	add_inspector_plugin(_inspector)
	# Samples referenced from outside the project are packed into exports.
	_export = preload("editor/export_plugin.gd").new()
	add_export_plugin(_export)
	add_tool_menu_item(MENU_ITEM, func() -> void: open_in_studio(""))
	# Reimported audio must not keep playing from the old decoded copy.
	EditorInterface.get_resource_filesystem().resources_reimported.connect(_on_resources_reimported)


func _exit_tree() -> void:
	var fs := EditorInterface.get_resource_filesystem()
	if fs and fs.resources_reimported.is_connected(_on_resources_reimported):
		fs.resources_reimported.disconnect(_on_resources_reimported)
	remove_tool_menu_item(MENU_ITEM)
	if _export:
		remove_export_plugin(_export)
		_export = null
	if _inspector:
		remove_inspector_plugin(_inspector)
		_inspector = null
	if _dialog:
		_dialog.queue_free()
		_dialog = null


func _get_plugin_name() -> String:
	return "WaveGraph"


func _on_resources_reimported(_paths: PackedStringArray) -> void:
	# Dropped decoded clips reload on next use.
	if ClassDB.class_has_method("WaveGraph", "clear_clip_cache"):
		ClassDB.class_call_static(&"WaveGraph", &"clear_clip_cache")


## Double-click on a .wavegraph or .wavemusic file: open it in Studio.
func _handles(object: Object) -> bool:
	return object is WaveGraph or object is WaveGraphMusic


func _edit(object: Object) -> void:
	var res := object as Resource
	if res == null or res.resource_path == "" or res.resource_path.contains("::"):
		return # embedded in a scene: the inspector shows its summary
	open_in_studio(res.resource_path)


## Opens WaveGraph Studio on this project, and on a file when given.
func open_in_studio(res_path: String) -> void:
	var now := Time.get_ticks_msec()
	if res_path != "" and now - int(_last_open.get(res_path, -100000)) < 1500:
		return
	_last_open[res_path] = now
	var configured := str(EditorInterface.get_editor_settings().get_setting(WGStudio.SETTING))
	var err := WGStudio.open(configured, res_path)
	if err == ERR_FILE_NOT_FOUND:
		_show_message(STUDIO_MISSING)
	elif err != OK:
		_show_message("WaveGraph Studio couldn't be started (%s)." % error_string(err))


func _show_message(text: String) -> void:
	if _dialog == null:
		_dialog = AcceptDialog.new()
		_dialog.title = "WaveGraph"
		EditorInterface.get_base_control().add_child(_dialog)
	_dialog.dialog_text = text
	_dialog.popup_centered()
