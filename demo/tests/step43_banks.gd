# SPDX-License-Identifier: Apache-2.0
extends WGTest
## Sound banks through the bridge: WaveGraph.load_bank() returns the bank's
## graphs as playable streams (offline renders and real-time players), its
## streamed clip runs through the runtime's I/O thread, inputs work, memory
## stats (also in the Live Link stats) count the bank, and a bank built for
## another mix rate sounds the same. Banks: tests/fixtures/banks (rebuild them with
## tools/build_test_banks.sh when the bank format changes).

const SOURCE_CLIP := "res://tests/fixtures/sine_mono_48k.wav" # the bank's tone.wav


func _ready() -> void:
	test_name = "STEP43"
	var rate := int(AudioServer.get_mix_rate())
	var bank_path := "res://tests/fixtures/banks/tone_%d.wgbank" % rate
	var other_path := "res://tests/fixtures/banks/tone_%d.wgbank" % (48000 if rate == 44100 else 44100)

	WaveGraph.reset_memory_stats()
	var before: Dictionary = WaveGraph.get_memory_stats()
	check("memory stats", before.has("bytes") and before.has("streams_max"), str(before.keys()))

	var graphs: Dictionary = WaveGraph.load_bank(bank_path)
	check("bank loads", graphs.size() == 1 and graphs.has("res://tone.wavegraph"), str(graphs.keys()))
	if not graphs.has("res://tone.wavegraph"):
		finish()
		return
	var g: WaveGraph = graphs["res://tone.wavegraph"]
	check("bank graph is a WaveGraph stream", g is AudioStream and g.resource_path == "res://tone.wavegraph", g.resource_path)
	check("bank graph is playable", g.is_playable(), str(g.get_diagnostics()))

	var mem: Dictionary = WaveGraph.get_memory_stats()
	var bytes: Dictionary = mem.get("bytes", {})
	check("memory counts the bank", int(bytes.get("bank", 0)) > int(before["bytes"].get("bank", 0)), str(bytes))
	check("memory counts the streamed clip's head", int(bytes.get("stream_resident", 0)) > int(before["bytes"].get("stream_resident", 0)), str(bytes))

	# Offline: the bank's PCM16 stream against the same graph from text with
	# the decoded source clip.
	var text := FileAccess.get_file_as_string("res://tests/fixtures/banks/src/tone.wavegraph").replace("res://tone.wav", SOURCE_CLIP)
	var ref := WaveGraph.new()
	check("source graph parses", ref.from_text(text) == OK)
	var frames := int(2.2 * rate)
	var a: PackedVector2Array = g.render_voice({}, frames, [], 1)
	var b: PackedVector2Array = ref.render_voice({}, frames, [], 1)
	check("bank render length", absi(a.size() - b.size()) <= 4 and absi(a.size() - 2 * rate) < rate / 10, "%d vs %d frames" % [a.size(), b.size()])
	# The project's clip is Godot's import (QOA), the bank's is the source WAV
	# as PCM16: compare level and envelope, not samples.
	var envelope := "same"
	for w in range(0, mini(a.size(), b.size()) - rate / 20, rate / 20):
		var ra := _rms(a, w, w + rate / 20)
		var rb := _rms(b, w, w + rate / 20)
		if absf(linear_to_db(ra) - linear_to_db(rb)) > 0.5:
			envelope = "%.2f s: %.4f vs %.4f RMS" % [float(w) / rate, ra, rb]
			break
	check("bank render matches the text graph (50 ms RMS within 0.5 dB)", envelope == "same", envelope)
	check("bank render plays the whole streamed clip (offline reads)", _rms(a, int(1.5 * rate), int(1.9 * rate)) > 0.3, "RMS %.3f at 1.5-1.9 s" % _rms(a, int(1.5 * rate), int(1.9 * rate)))
	check("bank render repeats", a == g.render_voice({}, frames, [], 1))
	check("bank render pitch", absf(measure_frequency(a, 0, rate / 4, rate * 7 / 4, rate) - 440.0) < 2.0)
	var half: PackedVector2Array = g.render_voice({"level": 0.5}, frames, [], 1)
	check("bank graph inputs", absf(peak(half) - 0.5 * peak(a)) < 0.01, "peak %.3f at level 0.5, %.3f at 1" % [peak(half), peak(a)])

	# Real time: a player streams the clip through the runtime's I/O thread.
	mem = WaveGraph.get_memory_stats()
	var started := int(mem.get("streams_started", 0))
	var starved := int(mem.get("starvations", 0))
	var player := AudioStreamPlayer.new()
	player.stream = g
	add_child(player)
	var names := []
	for p: Dictionary in player.get_property_list():
		names.append(p["name"])
	check("bank graph parameters", names.has("parameters/level"), str(names.filter(func(n: String) -> bool: return n.begins_with("parameters/"))))
	player.play()
	player.set("parameters/level", 0.25)
	await wait_seconds(0.6)
	mem = WaveGraph.get_memory_stats()
	check("a playing bank graph streams", int(mem.get("streams_started", 0)) > started, "started %d -> %d, active %d" % [started, int(mem.get("streams_started", 0)), int(mem.get("streams_active", 0))])
	check("the stream keeps up", int(mem.get("starvations", 0)) == starved, "%d starvations" % (int(mem.get("starvations", 0)) - starved))
	var stats: Dictionary = WaveGraph.live_request({"op": "stats"})
	var live_mem: Dictionary = stats.get("stats", {}).get("memory", {})
	check("Live Link stats carry memory", live_mem.has("bytes") and int(live_mem.get("streams_started", 0)) > started, str(live_mem.keys()))
	player.stop()
	player.stream = null
	player.queue_free()
	player = null

	# A bank for another mix rate is resampled: a player's device decides the rate.
	var other: Dictionary = WaveGraph.load_bank(other_path)
	check("a bank for another mix rate loads", other.has("res://tone.wavegraph"), str(other.keys()))
	if other.has("res://tone.wavegraph"):
		var o: PackedVector2Array = other["res://tone.wavegraph"].render_voice({}, frames, [], 1)
		check("its length", absi(o.size() - a.size()) <= 4, "%d vs %d frames" % [o.size(), a.size()])
		check("its pitch", absf(measure_frequency(o, 0, rate / 4, rate * 7 / 4, rate) - 440.0) < 2.0)
		var from := int(0.2 * rate)
		var to := int(1.9 * rate)
		check("its level", absf(linear_to_db(_rms(o, from, to)) - linear_to_db(_rms(a, from, to))) < 0.1, "%.4f vs %.4f RMS" % [_rms(o, from, to), _rms(a, from, to)])
	other.clear()
	check("a missing bank is refused", WaveGraph.load_bank("res://tests/fixtures/banks/none.wgbank").is_empty())

	# Released graphs give the bank's memory back.
	graphs.clear()
	g = null
	half = PackedVector2Array()
	# The audio server lets go of the stopped player's playback on its own
	# schedule: give it up to a second.
	for i in 50:
		await get_tree().process_frame
		mem = WaveGraph.get_memory_stats()
		if int(mem["bytes"].get("bank", 0)) == int(before["bytes"].get("bank", 0)):
			break
		await wait_seconds(0.02)
	check("memory returns when the bank's graphs go", int(mem["bytes"].get("bank", 0)) == int(before["bytes"].get("bank", 0)), str(mem["bytes"]))
	finish()


static func _rms(frames: PackedVector2Array, from: int, to: int) -> float:
	var sum := 0.0
	for i in range(from, mini(to, frames.size())):
		sum += frames[i].x * frames[i].x
	return sqrt(sum / maxf(1.0, float(mini(to, frames.size()) - from)))
