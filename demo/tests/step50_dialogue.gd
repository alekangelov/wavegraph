# SPDX-License-Identifier: Apache-2.0
extends WGTest
## Dialogue through the bridge: a .wgdialogue table, lines posted by id on
## nodes (WaveGraphDialogue.post / WaveGraph.post_dialogue) with line_started,
## subtitle and line_finished, the WaveGraphCaptions caption, languages with
## a fallback chain, per-language banks (also loaded by a bank pattern),
## late-bound media from user:// and from an AudioStream, placeholders for
## missing takes, conversations with branches, and the table's CSV round
## trip. Fixtures: tests/fixtures/dialogue (synthetic CC0 takes from
## tools/make_dialogue_fixtures.py; banks from tools/build_dialogue_banks.sh).

const TABLE := "res://tests/fixtures/dialogue/dialogue.wgdialogue"
const DIR := "res://tests/fixtures/dialogue/"

var _events: Array = []
var _captions: Array = []


func _ready() -> void:
	test_name = "STEP50"
	var rate := int(AudioServer.get_mix_rate())
	var d: Object = Engine.get_singleton("WaveGraphDialogue")
	d.line_started.connect(func(id, text): _events.append(["started", id, text]))
	d.line_finished.connect(func(id): _events.append(["finished", id]))
	d.subtitle.connect(func(text, duration): _events.append(["subtitle", text, duration]))
	d.conversation_line.connect(func(_h, node, line): _events.append(["conv", node, line]))
	d.conversation_finished.connect(func(id): _events.append(["conv_end", id]))
	WaveGraphCaptions.caption.connect(func(text, _dir, _loud, _dur, _src): _captions.append(text))

	# --- The table ---------------------------------------------------------
	check("table loads", d.load_table(TABLE) == OK)
	check("line ids", d.get_line_ids() == PackedStringArray(["guard_042", "guard_043", "guard_044", "player_001"]), str(d.get_line_ids()))
	check("languages", d.get_languages() == PackedStringArray(["en", "fr", "de"]), str(d.get_languages()))
	check("has_line", d.has_line("guard_042") and not d.has_line("nope"))
	check("line data", d.get_line("guard_042").get("speaker", "") == "guard")

	# --- English: the table's files ---------------------------------------
	d.set_language("en")
	var r: Dictionary = d.resolve("guard_042")
	check("resolve en", r.get("source") == "file" and r.get("language") == "en" and r.get("text") == "Halt! Who goes there?", str(r))
	check("resolve speaker name", r.get("speaker_name") == "Gate guard", str(r.get("speaker_name")))
	check("resolve visemes sidecar path", str(r.get("visemes", "")).ends_with("guard_042.wav.wgvisemes"), str(r.get("visemes")))

	var guard := Node3D.new()
	add_child(guard)
	_events.clear()
	_captions.clear()
	var h: int = d.post("guard_042", guard)
	check("post returns a handle", h > 0)
	check("line_started", _has(["started", "guard_042", "Halt! Who goes there?"]), str(_events))
	check("first subtitle at once", _events.any(func(e): return e[0] == "subtitle" and e[1] == "Halt!" and absf(e[2] - 0.5) < 0.01), str(_events))
	var player = d.get_player(h)
	check("plays on an AudioStreamPlayer3D under the node", player is AudioStreamPlayer3D and player.get_parent() == guard, str(player))
	check("line info", d.get_line_info(h).get("duration", 0.0) > 1.1, str(d.get_line_info(h)))
	var info: Dictionary = d.get_line_info(h)
	check("line duration from the take", absf(float(info.get("duration", 0.0)) - 1.2) < 0.02, str(info.get("duration")))
	# The line's graph renders the take offline too.
	var line_stream: WaveGraph = player.stream
	var frames: PackedVector2Array = line_stream.render_voice({}, 3 * rate, [], 1)
	check("line graph renders the take", absi(frames.size() - int(1.2 * rate)) < rate / 20 and peak(frames) > 0.2, "%d frames, peak %.3f" % [frames.size(), peak(frames)])
	await _wait_for(func(): return _has(["finished", "guard_042"]), 4.0)
	check("second cue", _events.any(func(e): return e[0] == "subtitle" and e[1] == "Who goes there?"), str(_events))
	check("line_finished", _has(["finished", "guard_042"]), str(_events))
	check("player freed after the line", not is_instance_valid(player) or player.is_queued_for_deletion())
	check("caption from the line graph's Caption node", _captions.has("Halt! Who goes there?"), str(_captions))
	check("handle no longer playing", not d.is_playing(h))

	# WaveGraph.post_dialogue: the same call; no node plays unpositioned.
	_events.clear()
	var h2: int = WaveGraph.post_dialogue("player_001")
	check("WaveGraph.post_dialogue", h2 > 0 and d.get_player(h2) is AudioStreamPlayer, str(d.get_player(h2)))
	var pb = d.get_playback(h2)
	check("the line's playback is a WaveGraphPlayback (lip sync reads it)", pb is WaveGraphPlayback, str(pb))
	d.stop(h2)
	check("stop ends the line", not d.is_playing(h2) and _has(["finished", "player_001"]))

	# --- Languages: chain and fallback -------------------------------------
	d.set_language("fr")
	check("language", d.get_language() == "fr")
	check("chain fr", d.get_language_chain() == PackedStringArray(["fr", "en"]), str(d.get_language_chain()))
	r = d.resolve("guard_042")
	check("fr take", r.get("source") == "file" and r.get("language") == "fr" and r.get("text") == "Halte ! Qui va là ?", str(r))
	r = d.resolve("guard_043")
	check("missing fr take falls back to en audio, fr text", r.get("language") == "en" and r.get("text") == "Circulez." and r.get("text_language") == "fr", str(r))
	r = d.resolve("guard_044")
	check("no take anywhere: placeholder, en text", r.get("source") == "placeholder" and r.get("text") == "Intruder! Sound the alarm!", str(r))
	d.set_language("fr-CA")
	check("chain fr-CA (fallback list, base, default)", d.get_language_chain() == PackedStringArray(["fr-CA", "fr", "en"]), str(d.get_language_chain()))
	check("fr-CA plays fr", d.resolve("guard_042").get("language") == "fr")

	# Placeholder: plays a quiet murmur as long as the text takes to read.
	d.set_language("en")
	_events.clear()
	var hp: int = d.post("guard_044", guard)
	check("placeholder posts", hp > 0 and d.get_line_info(hp).get("source") == "placeholder", str(d.get_line_info(hp)))
	var ph: PackedVector2Array = (d.get_player(hp).stream as WaveGraph).render_voice({}, 5 * rate, [], 1)
	var est: float = d.call_table("placeholder_seconds", ["guard_044"])
	check("placeholder length = reading time", absi(ph.size() - int(est * rate)) < rate / 10 and est > 1.5, "%d frames, %.2f s estimated" % [ph.size(), est])
	check("placeholder is quiet but audible", peak(ph) > 0.005 and peak(ph) < 0.1, "peak %.4f" % peak(ph))
	d.stop(hp)

	# --- Per-language banks -------------------------------------------------
	var fr_bank := DIR + "banks/dialogue-fr-%d.wgbank" % rate
	var info_b: Dictionary = d.load_bank(fr_bank)
	check("fr bank loads", Array(info_b.get("languages", [])) == ["fr"] and int(info_b.get("lines", 0)) == 1, str(info_b))
	d.set_language("fr")
	r = d.resolve("guard_042")
	check("fr line from the bank", r.get("source") == "bank" and r.get("language") == "fr", str(r))
	var hb: int = d.post("guard_042", guard)
	var bank_frames: PackedVector2Array = (d.get_player(hb).stream as WaveGraph).render_voice({}, 3 * rate, [], 1)
	check("bank line renders (streamed take)", absi(bank_frames.size() - int(1.4 * rate)) < rate / 20 and peak(bank_frames) > 0.2, "%d frames, peak %.3f" % [bank_frames.size(), peak(bank_frames)])
	d.stop(hb)
	check("unload the fr bank", d.unload_banks("fr") == 1 and d.resolve("guard_042").get("source") == "file")
	# A bank pattern loads the chain's banks on set_language and drops the rest.
	d.bank_pattern = DIR + "banks/dialogue-{language}-%d.wgbank" % rate
	d.set_language("de")
	var langs := []
	for b in d.get_banks():
		langs.append_array(b.get("languages", []))
	check("pattern loads the de bank", langs == ["de"], str(d.get_banks()))
	d.set_language("fr")
	langs = []
	for b in d.get_banks():
		langs.append_array(b.get("languages", []))
	check("switching to fr swaps the banks", langs == ["fr"], str(d.get_banks()))
	d.bank_pattern = ""
	d.unload_banks()
	d.set_language("en")

	# --- Late-bound media ---------------------------------------------------
	# A file the game got at run time (DLC, user content): copied to user://.
	var bytes := FileAccess.get_file_as_bytes(DIR + "en/guard_043.wav")
	var f := FileAccess.open("user://dlc_guard_044.wav", FileAccess.WRITE)
	f.store_buffer(bytes)
	f.close()
	check("set_media from user://", d.set_media("guard_044", "en", "user://dlc_guard_044.wav") == OK)
	r = d.resolve("guard_044")
	check("late-bound file wins", r.get("source") == "media", str(r))
	var hm: int = d.post("guard_044", guard)
	var mf: PackedVector2Array = (d.get_player(hm).stream as WaveGraph).render_voice({}, 3 * rate, [], 1)
	check("late-bound file plays", absi(mf.size() - int(0.9 * rate)) < rate / 20 and peak(mf) > 0.2, "%d frames, peak %.3f" % [mf.size(), peak(mf)])
	d.stop(hm)
	# Any AudioStream (TTS output): here an imported take.
	check("set_media_stream", d.set_media_stream("guard_043", "fr", load(DIR + "en/player_001.wav")) == OK)
	d.set_language("fr")
	r = d.resolve("guard_043")
	check("late-bound stream for fr", r.get("source") == "media" and r.get("language") == "fr", str(r))
	d.clear_media("guard_043", "fr")
	d.clear_media("guard_044", "en")
	check("clear_media", d.resolve("guard_043").get("language") == "en" and d.resolve("guard_044").get("source") == "placeholder")
	d.set_language("en")

	# --- Conversations ------------------------------------------------------
	var player_node := Node3D.new()
	add_child(player_node)
	_events.clear()
	var hc: int = d.play_conversation("gate", {"guard": guard, "player": player_node})
	check("conversation starts", hc > 0 and d.is_conversation_playing(hc))
	await _wait_for(func(): return _has(["conv_end", "gate"]), 6.0)
	var order := _events.filter(func(e): return e[0] == "conv").map(func(e): return e[2])
	check("default branch: guard then player", order == ["guard_042", "player_001"], str(order))
	d.set_variable("alert", "on")
	check("variable", d.get_variable("alert") == "on")
	_events.clear()
	hc = d.play_conversation("gate", {"guard": guard, "player": player_node})
	await _wait_for(func(): return _has(["conv_end", "gate"]), 8.0)
	order = _events.filter(func(e): return e[0] == "conv").map(func(e): return e[2])
	check("alert branch: guard then alarm", order == ["guard_042", "guard_044"], str(order))
	d.set_variable("alert", null)
	check("next_line", d.next_line("gate", "").get("line") == "guard_042" and d.next_line("gate", "hello").get("line") == "player_001")

	# --- Table: CSV round trip, report --------------------------------------
	var csv: String = d.call_table("export_table", [","])
	check("export csv header", csv.begins_with("id,speaker,notes,tags,max_duration,text:en,file:en"), csv.left(80))
	var before := FileAccess.get_file_as_string(TABLE)
	var rep: Dictionary = d.call_table("import_table", [csv, ","])
	check("import csv merges by id", int(rep.get("added", -1)) == 0 and int(rep.get("updated", -1)) == 4, str(rep))
	var after: String = d.call_table("get_document")["lines"][0]["text"]["fr"]
	check("round trip keeps text", after == "Halte ! Qui va là ?", after)
	var report: Dictionary = d.call_table("report", [["de"]])
	check("report: de missing takes", (report["languages"]["de"]["missing_files"] as Array).size() == 3, str(report["languages"]["de"]))
	check("table text unchanged on disk", FileAccess.get_file_as_string(TABLE) == before)

	finish()


func _has(event: Array) -> bool:
	for e in _events:
		if e == event:
			return true
	return false


func _wait_for(cond: Callable, timeout: float) -> void:
	var t := 0.0
	while not cond.call() and t < timeout:
		await get_tree().create_timer(0.05).timeout
		t += 0.05
