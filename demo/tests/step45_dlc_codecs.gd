# SPDX-License-Identifier: Apache-2.0
extends WGTest
## Vorbis and Opus clips and DLC banks through the bridge.
##
## Codecs: the base bank's tone plays from Vorbis and Opus in memory and from
## a streamed Opus clip; each renders at the right pitch and level, repeats
## bit for bit, the streamed clip renders exactly like the same clip in
## memory, a Vorbis loop keeps its level across the seams, and real-time
## players stream without starving (and, in audit builds, mix without
## allocating).
##
## DLC: a patch bank ("dlc", requires "base" 1) is refused before its base,
## then overrides a base graph by name and replaces a base clip by name (the
## base graph that plays it is rebound); the manifest loads both in order;
## a bank packed into a .pck loads through Godot's file access.
## Banks: tests/fixtures/banks/dlc_* (tools/build_test_banks.sh).

const SOURCE_CLIP := "res://tests/fixtures/sine_mono_48k.wav" # the source of the banks' tone.wav
const DIR := "res://tests/fixtures/banks/"


func _ready() -> void:
	test_name = "STEP45"
	var rate := int(AudioServer.get_mix_rate())
	var base_path := DIR + "dlc_base_%d.wgbank" % rate
	var patch_path := DIR + "dlc_patch_%d.wgbank" % rate
	var frames := int(2.2 * rate)

	# Identity without loading.
	var info: Dictionary = WaveGraph.get_bank_info(patch_path)
	var req: Array = info.get("requires", [])
	check("patch identity", info.get("name") == "dlc" and info.get("kind") == "patch" and req.size() == 1 and req[0].get("name") == "base" and int(req[0].get("min_version")) == 1, str(info))
	check("bank format 2", int(info.get("format_version", 0)) == 2, str(info.get("format_version")))

	# A patch needs its base loaded first (prints the reason).
	check("a patch without its base is refused", WaveGraph.load_bank(patch_path).is_empty())
	var base: Dictionary = WaveGraph.load_bank(base_path)
	check("base loads", base.size() == 5, str(base.keys()))
	if base.size() != 5:
		finish()
		return

	# Codecs against the decoded source clip.
	var text := FileAccess.get_file_as_string(DIR + "src/tone.wavegraph").replace("res://tone.wav", SOURCE_CLIP)
	var ref := WaveGraph.new()
	check("reference graph parses", ref.from_text(text) == OK)
	var want: PackedVector2Array = ref.render_voice({}, frames, [], 1)
	var renders := {}
	for name: String in ["res://tone_vorbis.wavegraph", "res://tone_opus.wavegraph", "res://tone_stream_opus.wavegraph"]:
		var g: WaveGraph = base[name]
		var a: PackedVector2Array = g.render_voice({}, frames, [], 1)
		renders[name] = a
		var f := measure_frequency(a, 0, rate / 4, rate * 7 / 4, rate)
		check(name + " pitch", absf(f - 440.0) < 2.0, "%.2f Hz" % f)
		var la := linear_to_db(_rms(a, rate / 4, rate * 7 / 4))
		var lb := linear_to_db(_rms(want, rate / 4, rate * 7 / 4))
		check(name + " level like the decoded clip (within 1 dB)", absf(la - lb) < 1.0, "%.2f vs %.2f dB" % [la, lb])
		check(name + " repeats bit for bit", a == g.render_voice({}, frames, [], 1))
	check("streamed Opus renders exactly like Opus in memory", renders["res://tone_stream_opus.wavegraph"] == renders["res://tone_opus.wavegraph"])
	# A Vorbis loop (0.5-1.5 s, 50 ms seam): no dips at the seams.
	var loop: PackedVector2Array = (base["res://loop_vorbis.wavegraph"] as WaveGraph).render_voice({}, 4 * rate, [], 1)
	var mean := _rms(loop, rate / 10, 4 * rate - rate / 10)
	var worst := 1.0
	for w in range(rate / 10, 4 * rate - rate / 10, rate / 50):
		worst = minf(worst, _rms(loop, w, w + rate / 50) / maxf(mean, 1e-9))
	check("Vorbis loop keeps its level across the seams (20 ms windows)", loop.size() >= 4 * rate - 4 and worst > 0.8, "worst window %.2f of the mean" % worst)

	# Real time: codec clips decode on the audio thread, one streams.
	var mem: Dictionary = WaveGraph.get_memory_stats()
	var started := int(mem.get("streams_started", 0))
	var starved := int(mem.get("starvations", 0))
	WaveGraph.reset_mix_stats()
	var players := []
	for name: String in ["res://tone_stream_opus.wavegraph", "res://loop_vorbis.wavegraph", "res://tone_vorbis.wavegraph"]:
		var p := AudioStreamPlayer.new()
		p.stream = base[name]
		add_child(p)
		p.play()
		players.append(p)
	await wait_seconds(0.6)
	mem = WaveGraph.get_memory_stats()
	check("a streamed Opus clip streams", int(mem.get("streams_started", 0)) > started, "%d -> %d" % [started, int(mem.get("streams_started", 0))])
	check("no starvation", int(mem.get("starvations", 0)) == starved, "%d" % (int(mem.get("starvations", 0)) - starved))
	check("decoders are charged to readers memory", int(mem.get("bytes", {}).get("readers", 0)) > 0, str(mem.get("bytes")))
	var stats := WaveGraph.get_mix_stats()
	if stats.audit:
		check("zero allocations decoding Vorbis/Opus on the audio thread", stats.allocations == 0, str(stats.allocations))
	else:
		print("STEP45 note: not an audit build; allocation count not checked")
	for p: AudioStreamPlayer in players:
		p.stop()
		p.queue_free()
	players.clear()

	# The patch: overrides a graph, replaces a clip (the base's hit is rebound).
	var base_hit: PackedVector2Array = (base["res://hit.wavegraph"] as WaveGraph).render_voice({}, rate / 2, [], 1)
	check("base hit plays 330 Hz", absf(measure_frequency(base_hit, 0, rate / 10, rate * 4 / 10, rate) - 330.0) < 3.0)
	var patch: Dictionary = WaveGraph.load_bank(patch_path)
	check("the patch loads after its base", patch.size() == 2, str(patch.keys()))
	var over := WaveGraph.find_bank_graph("res://tone_opus.wavegraph")
	var of := measure_frequency(over.render_voice({}, rate / 2, [], 1), 0, rate / 10, rate * 4 / 10, rate) if over != null else 0.0
	check("a patch graph overrides the base's (Opus, crossings over 0.3 s)", absf(of - 660.0) < 6.0, "%.2f Hz" % of)
	var rebound := WaveGraph.find_bank_graph("res://hit.wavegraph")
	var rb: PackedVector2Array = rebound.render_voice({}, rate / 2, [], 1) if rebound != null else PackedVector2Array()
	check("a base graph plays the patch's clip (rebound)", rb.size() > 0 and absf(measure_frequency(rb, 0, rate / 10, rate * 4 / 10, rate) - 660.0) < 3.0)
	check("the base's own handle still plays its clip", (base["res://hit.wavegraph"] as WaveGraph).render_voice({}, rate / 2, [], 1) == base_hit)
	check("a base graph the patch doesn't touch resolves to the base", WaveGraph.find_bank_graph("res://tone_vorbis.wavegraph") != null)
	var loaded := WaveGraph.get_loaded_banks()
	var names := loaded.map(func(b: Dictionary) -> String: return b.get("name", ""))
	check("loaded banks in order", names.find("base") >= 0 and names.find("dlc") > names.find("base"), str(loaded))

	# The manifest: load order and hashes (both banks are loaded already;
	# loading the same versions again is fine).
	var m: Dictionary = WaveGraph.load_bank_manifest(DIR + "dlc_%d.manifest.json" % rate)
	check("manifest loads base then dlc", m.get("banks", []) == ["base", "dlc"], str(m.get("banks")))
	var mg: Dictionary = m.get("graphs", {})
	check("manifest graphs resolve through the patch", mg.has("res://hit.wavegraph") and absf(measure_frequency((mg["res://hit.wavegraph"] as WaveGraph).render_voice({}, rate / 2, [], 1), 0, rate / 10, rate * 4 / 10, rate) - 660.0) < 3.0, str(mg.keys()))

	# A bank inside a .pck (exported games): through Godot's file access.
	var pck := "user://wg_step45.pck"
	var packer := PCKPacker.new()
	check("pack a bank", packer.pck_start(pck) == OK and packer.add_file("res://pck_dlc/base.wgbank", ProjectSettings.globalize_path(base_path)) == OK and packer.flush() == OK)
	check("mount the pack", ProjectSettings.load_resource_pack(pck))
	var packed: Dictionary = WaveGraph.load_bank("res://pck_dlc/base.wgbank")
	check("a bank loads from inside a .pck", packed.size() == 5, str(packed.keys()))
	if packed.has("res://tone_stream_opus.wavegraph"):
		check("its streamed clip renders like the file's", (packed["res://tone_stream_opus.wavegraph"] as WaveGraph).render_voice({}, frames, [], 1) == renders["res://tone_stream_opus.wavegraph"])
	finish()


static func _rms(frames: PackedVector2Array, from: int, to: int) -> float:
	var sum := 0.0
	for i in range(from, mini(to, frames.size())):
		sum += frames[i].x * frames[i].x
	return sqrt(sum / maxf(1.0, float(mini(to, frames.size()) - from)))
