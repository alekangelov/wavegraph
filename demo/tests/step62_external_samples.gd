extends WGTest
## Samples referenced from outside the project (WaveGraph Studio's Samples
## panel references them in place): graphs and music play a WAV by absolute
## path through the runtime's raw decoder, the resource loaders don't report
## those paths as Godot dependencies, a raw file that is only a file (as the
## export plugin packs it) plays too, FLAC is refused with a clear error, and
## the export plugin finds, maps and rewrites the paths in a document's text.

const ExportPlugin := preload("res://addons/wavegraph/editor/export_plugin.gd")
const IMPORTED := "res://tests/fixtures/music/tone.wav"

var rate := 44100.0
var dir := ""


func _ready() -> void:
	test_name = "STEP62"
	rate = AudioServer.get_mix_rate()
	dir = OS.get_user_data_dir().path_join("wg_external_samples")
	DirAccess.make_dir_recursive_absolute(dir)
	var wav := dir.path_join("My Library/kick 01.wav")
	DirAccess.make_dir_recursive_absolute(wav.get_base_dir())
	_write_wav(wav, 0.4)
	_graph(wav)
	_music(wav)
	_raw_user_path()
	_flac()
	_dependencies(wav)
	_export_rewrite(wav)
	finish()


func _write_wav(path: String, seconds: float) -> void:
	var n := int(44100 * seconds)
	var data := PackedByteArray()
	data.resize(n * 2)
	for i in n:
		var v := sin(TAU * 220.0 * i / 44100.0) * 0.5
		data.encode_s16(i * 2, int(v * 32767.0))
	var s := AudioStreamWAV.new()
	s.format = AudioStreamWAV.FORMAT_16_BITS
	s.mix_rate = 44100
	s.stereo = false
	s.data = data
	s.save_to_wav(path)


func _graph(path: String) -> void:
	var g := WGFixtures.footstep_graph([path], [path])
	var out := g.render_voice({}, int(rate * 1.0))
	check("a graph plays a WAV referenced by absolute path", WGTest.peak(out) > 0.05, "peak %.3f, diagnostics %s" % [WGTest.peak(out), str(g.get_diagnostics())])


func _music(path: String) -> void:
	var m := WaveGraphMusic.new()
	m.add_segment("a", 1)
	m.add_stem("a", "main", path)
	m.add_state("s")
	m.add_to_playlist("s", "a")
	var out := m.render_music(int(rate * 1.0))
	check("a music stem plays a WAV referenced by absolute path", WGTest.peak(out) > 0.05, "peak %.3f" % WGTest.peak(out))


func _raw_user_path() -> void:
	# Not imported, only a file Godot's FileAccess can read (like a raw file in the game's pack).
	var p := "user://wg_external_samples/raw.wav"
	_write_wav(ProjectSettings.globalize_path(p), 0.3)
	var g := WGFixtures.footstep_graph([p], [p])
	var out := g.render_voice({}, int(rate * 1.0))
	check("a raw file behind a virtual path (user://, a pack) plays", WGTest.peak(out) > 0.05, "peak %.3f" % WGTest.peak(out))


func _flac() -> void:
	var p := dir.path_join("not_supported.flac")
	var f := FileAccess.open(p, FileAccess.WRITE)
	f.store_string("fLaC fake")
	f.close()
	var g := WGFixtures.footstep_graph([p], [p])
	var out := g.render_voice({}, int(rate * 0.5))
	check("FLAC from outside the project is refused (silent, no crash)", WGTest.peak(out) == 0.0, "peak %.3f" % WGTest.peak(out))


func _dependencies(path: String) -> void:
	var g := WGFixtures.footstep_graph([path, IMPORTED], [path])
	var file := "user://wg_external_samples/deps.wavegraph"
	var f := FileAccess.open(file, FileAccess.WRITE)
	f.store_string(g.to_text())
	f.close()
	var deps := ResourceLoader.get_dependencies(file)
	var has_abs := false
	var has_res := false
	for d in deps:
		has_abs = has_abs or str(d).contains("My Library")
		has_res = has_res or str(d).contains(IMPORTED)
	check("dependencies list res:// clips, not absolute ones", has_res and not has_abs, str(deps))


func _export_rewrite(path: String) -> void:
	var g := WGFixtures.footstep_graph([path, IMPORTED], [path])
	var text := g.to_text()
	var found := ExportPlugin.external_paths(text)
	check("export: finds the absolute clip once, not the res:// one", found.size() == 1 and ExportPlugin.normalized(found[0]) == path.replace("\\", "/"), str(found))
	var dest := ExportPlugin.destination(path)
	check("export: destination is under res://wavegraph_samples with the file name", dest.begins_with("res://wavegraph_samples/") and dest.ends_with("/kick 01.wav"), dest)
	check("export: the same file always maps to the same place", ExportPlugin.destination(path) == dest and ExportPlugin.destination(dir.path_join("Other/kick 01.wav")) != dest)
	var map := {}
	for src in found:
		map[src] = dest
	var out := ExportPlugin.rewrite(text, map)
	var g2 := WaveGraph.new()
	check("export: the rewritten document parses", g2.from_text(out) == OK)
	var clips := g2.get_clip_paths()
	check("export: it names the packed copy and keeps res:// clips", clips.has(dest) and clips.has(IMPORTED) and not str(clips).contains("My Library"), str(clips))
	var win := "{\"clip\": \"C:\\\\Samples\\\\Loops\\\\beat.ogg\"}"
	var wf := ExportPlugin.external_paths(win)
	check("export: Windows paths with escaped backslashes", wf.size() == 1 and ExportPlugin.normalized(wf[0]) == "C:/Samples/Loops/beat.ogg", str(wf))
