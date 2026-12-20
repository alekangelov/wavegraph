# SPDX-License-Identifier: Apache-2.0
extends WGTest
## The editor plugin that replaced the in-Godot graph editor: it opens files in
## WaveGraph Studio (finding Studio, the command line) and shows a read-only
## summary of graphs and music. Launching Studio itself isn't tested (no
## process is started).


func _ready() -> void:
	test_name = "STEP42"
	_scripts()
	_command()
	_find()
	_summary()
	finish()


func _scripts() -> void:
	for path in ["res://addons/wavegraph/plugin.gd", "res://addons/wavegraph/editor/inspector.gd", "res://addons/wavegraph/editor/studio.gd"]:
		var s: Script = load(path)
		check("%s loads" % path.get_file(), s != null and s.can_instantiate())
	check("the GDScript graph editor is gone", not DirAccess.dir_exists_absolute("res://addons/wavegraph/editor/fonts") and not FileAccess.file_exists("res://addons/wavegraph/editor/graph_view.gd"))
	var cfg := ConfigFile.new()
	cfg.load("res://addons/wavegraph/wavegraph.gdextension")
	check("exports carry the runtime library", cfg.has_section("dependencies") and str(cfg.get_value("dependencies", "windows.x86_64", {})).contains("wavegraph_runtime"))


func _command() -> void:
	var project := ProjectSettings.globalize_path("res://")
	var cmd := WGStudio.command("C:/Tools/WaveGraphStudio.exe", project, "res://footsteps.wavegraph")
	check("Studio opens the project folder, then the file", cmd[0] == "C:/Tools/WaveGraphStudio.exe" and cmd[1] == PackedStringArray([project, ProjectSettings.globalize_path("res://footsteps.wavegraph")]), str(cmd))
	cmd = WGStudio.command("C:/Tools/WaveGraphStudio.exe", project, "")
	check("or just the project", cmd[1] == PackedStringArray([project]), str(cmd))
	cmd = WGStudio.command("/Applications/WaveGraph Studio.app", project, "")
	check("a macOS bundle opens through open -a", cmd[0] == "open" and (cmd[1] as PackedStringArray).has("/Applications/WaveGraph Studio.app"), str(cmd))


func _find() -> void:
	var old_env := OS.get_environment("WAVEGRAPH_STUDIO")
	OS.set_environment("WAVEGRAPH_STUDIO", "")
	var missing := "user://no_studio_here.exe"
	var found := WGStudio.find_executable(ProjectSettings.globalize_path(missing))
	check("a configured path that doesn't exist isn't used", found != ProjectSettings.globalize_path(missing))
	var fake := ProjectSettings.globalize_path("user://step42_fake_studio.exe")
	var f := FileAccess.open(fake, FileAccess.WRITE)
	f.store_string("not really Studio")
	f.close()
	check("the configured path wins", WGStudio.find_executable(fake) == fake)
	OS.set_environment("WAVEGRAPH_STUDIO", fake)
	check("the WAVEGRAPH_STUDIO variable is used", WGStudio.find_executable("") == fake)
	OS.set_environment("WAVEGRAPH_STUDIO", old_env)
	DirAccess.remove_absolute(fake)


func _summary() -> void:
	var g: WaveGraph = load("res://footsteps.wavegraph")
	var info := WGStudio.summary(g)
	var labels := (info.rows as Array).map(func(r: Array) -> String: return str(r[0]))
	var inputs := g.get_inputs().map(func(d: Dictionary) -> String: return str(d.name))
	check("the summary lists every input", inputs.all(func(n: String) -> bool: return labels.has(n)) and labels.has("Nodes"), str(labels))
	check("and the graph's diagnostics", info.diagnostics == g.get_diagnostics())
	check("a summary is titled by the file", info.title == "footsteps.wavegraph", str(info.title))
	var broken := WaveGraph.new()
	broken.add_node("on_play", Vector2.ZERO)
	var b := WGStudio.summary(broken)
	check("a graph that can't play shows why", (b.diagnostics as Array).any(func(d: Dictionary) -> bool: return d.severity == "error"), str(b.diagnostics))
	var m := WaveGraphMusic.new()
	m.add_state("explore")
	m.add_parameter("intensity", 0.5, 0.0, 1.0)
	var mi := WGStudio.summary(m)
	var mlabels := (mi.rows as Array).map(func(r: Array) -> String: return str(r[0]))
	check("music summaries list states and parameters", mlabels.has("States") and mlabels.has("intensity"), str(mlabels))
