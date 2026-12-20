# SPDX-License-Identifier: Apache-2.0
@tool
class_name WGStudio
extends RefCounted
## Opening WaveGraph files in WaveGraph Studio, the authoring app. Studio
## opens this Godot project's folder and edits its files in place.
##
## Where Studio is: Editor Settings > WaveGraph > Studio > Path, else the
## WAVEGRAPH_STUDIO environment variable, else the default install folder.

const SETTING := "wavegraph/studio/path"
const EXE_WINDOWS := "WaveGraphStudio.exe"


## Adds the Studio path to Editor Settings (a global file path).
static func register_setting(settings: EditorSettings) -> void:
	if not settings.has_setting(SETTING):
		settings.set_setting(SETTING, "")
	settings.set_initial_value(SETTING, "", false)
	settings.add_property_info({
		"name": SETTING,
		"type": TYPE_STRING,
		"hint": PROPERTY_HINT_GLOBAL_FILE,
		"hint_string": "*.exe" if OS.get_name() == "Windows" else "",
	})


## Places Studio is installed by default on this platform.
static func default_locations() -> PackedStringArray:
	var out := PackedStringArray()
	match OS.get_name():
		"Windows":
			var local := OS.get_environment("LOCALAPPDATA")
			if local != "":
				out.append(local.path_join("Programs/WaveGraph Studio").path_join(EXE_WINDOWS))
			var pf := OS.get_environment("ProgramFiles")
			if pf != "":
				out.append(pf.path_join("WaveGraph Studio").path_join(EXE_WINDOWS))
		"macOS":
			out.append("/Applications/WaveGraph Studio.app")
		_:
			out.append("/usr/bin/wavegraph-studio")
			out.append("/usr/local/bin/wavegraph-studio")
			out.append(OS.get_environment("HOME").path_join(".local/bin/wavegraph-studio"))
	return out


## The Studio executable to run, or "" when none is found. p_configured is the
## Editor Settings value (may be empty).
static func find_executable(configured: String) -> String:
	for candidate in [configured, OS.get_environment("WAVEGRAPH_STUDIO")]:
		if candidate != "" and (FileAccess.file_exists(candidate) or DirAccess.dir_exists_absolute(candidate)):
			return candidate
	for candidate in default_locations():
		if FileAccess.file_exists(candidate) or DirAccess.dir_exists_absolute(candidate):
			return candidate
	return ""


## The command line that opens p_res_path (res://..., or "" for the project
## only): [program, arguments]. Studio takes the project folder, then a file.
static func command(executable: String, project_dir: String, res_path: String) -> Array:
	var args := PackedStringArray([project_dir])
	if res_path != "":
		args.append(ProjectSettings.globalize_path(res_path))
	if executable.ends_with(".app"):
		# macOS bundle: open it with the arguments.
		var open_args := PackedStringArray(["-a", executable, "--args"])
		open_args.append_array(args)
		return ["open", open_args]
	return [executable, args]


## Opens Studio on the project (and a file). Returns OK, or ERR_FILE_NOT_FOUND
## when Studio isn't installed (the caller explains), or the launch error.
static func open(configured: String, res_path: String) -> Error:
	var exe := find_executable(configured)
	if exe == "":
		return ERR_FILE_NOT_FOUND
	var cmd := command(exe, ProjectSettings.globalize_path("res://"), res_path)
	var pid := OS.create_process(cmd[0], cmd[1])
	return OK if pid > 0 else ERR_CANT_FORK


## A read-only summary of a graph or music for the inspector: inputs or
## parameters, and the compile diagnostics. { title, rows: [[label, value]],
## diagnostics: [{ severity, message }] }.
static func summary(resource: Resource) -> Dictionary:
	var rows := []
	var diags := []
	var title := resource.resource_path.get_file() if resource.resource_path != "" else resource.get_class()
	if resource is WaveGraph:
		var g := resource as WaveGraph
		rows.append(["Nodes", str(g.get_node_ids().size())])
		for input: Dictionary in g.get_inputs():
			var value := ""
			match str(input.type):
				"trigger":
					value = "trigger"
				"bool":
					value = "bool = %s" % ("true" if float(input.default) != 0.0 else "false")
				"enum":
					value = "enum: %s" % ", ".join(PackedStringArray(input.options))
				_:
					value = "float %s .. %s = %s" % [snapped(float(input.min), 0.001), snapped(float(input.max), 0.001), snapped(float(input.default), 0.001)]
			if str(input.mode) == "on_play" and str(input.type) != "trigger":
				value += " (on play)"
			rows.append([str(input.name), value])
		if g.category != "":
			rows.append(["Category", g.category])
		diags = g.get_diagnostics()
	elif resource is WaveGraphMusic:
		var m := resource as WaveGraphMusic
		rows.append(["Tempo", "%s BPM, %d/%d" % [snapped(m.bpm, 0.01), m.beats_per_bar, m.beat_unit]])
		rows.append(["States", ", ".join(m.get_state_names())])
		rows.append(["Segments", str(m.get_segment_names().size())])
		for p: Dictionary in m.get_parameters():
			rows.append([str(p.name), "float %s .. %s = %s" % [snapped(float(p.min), 0.001), snapped(float(p.max), 0.001), snapped(float(p.default), 0.001)]])
		diags = m.get_diagnostics()
	return {"title": title, "rows": rows, "diagnostics": diags}
