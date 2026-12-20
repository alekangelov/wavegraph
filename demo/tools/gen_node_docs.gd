extends SceneTree
## Writes docs/nodes.md from the node catalog: godot --headless --path demo -s res://tools/gen_node_docs.gd

const ORDER := ["Structure", "Source", "Synth", "Event", "Control", "Mix", "Effect"]
const UNITS := {"semitones": "semitones", "ms": "ms", "hz": "Hz", "q": "Q", "db": "dB", "linear": "× (linear gain)", "0-1": "0–1", "pan": "−1 (left) to +1 (right)", "m": "m", "m/s": "m/s", "kg": "kg", "deg": "degrees", "j": "J", "bpm": "BPM"}


func _init() -> void:
	var catalog: Array = WaveGraph.get_node_catalog().filter(func(e: Dictionary) -> bool: return e.get("pack", "") == "")
	var md := PackedStringArray()
	md.append("# Node reference")
	md.append("")
	md.append("Generated from the engine's node catalog by `demo/tools/gen_node_docs.gd`. Pin types: **trigger** (an event), **audio**, **float** (a number; may have a unit), **enum** (a choice), **bool**, **clip**. A float with a unit only connects to the same unit or to a unitless pin; map units with Math or Curve.")
	md.append("")
	md.append("Unconnected number inputs use the value typed on the node. Nodes that can't reach the Output are left out of the build (and listed as warnings).")
	for category in ORDER:
		var entries := catalog.filter(func(e: Dictionary) -> bool: return e.category == category)
		if entries.is_empty():
			continue
		md.append("")
		md.append("## %s" % category)
		for e: Dictionary in entries:
			md.append("")
			md.append("### %s" % e.title)
			md.append("")
			md.append("`%s` · %s" % [e.id, {0: "structural", 1: "core set 1", 2: "core set 2", 3: "added in 0.1", 4: "added in 1.0", 5: "added after 1.0"}.get(e.set, "")])
			md.append("")
			md.append(e.description)
			if not e.inputs.is_empty():
				md.append("")
				md.append("| Input | Type | Default | Range |")
				md.append("|---|---|---|---|")
				for p: Dictionary in e.inputs:
					var t: String = p.type + ("" if p.unit == "" else " (%s)" % UNITS.get(p.unit, p.unit))
					var numeric: bool = p.type in ["float", "enum", "bool"]
					var range_text := "" if not numeric or p.min < -1e8 else "%s to %s" % [_num(p.min), _num(p.max)]
					md.append("| %s | %s | %s | %s |" % [p.label, t, _num(p.default) if numeric else "", range_text])
			if not e.outputs.is_empty():
				md.append("")
				md.append("Outputs: " + ", ".join(e.outputs.map(func(p: Dictionary) -> String: return "%s (%s)" % [p.label, p.type])) + ".")
			if not (e.properties as Dictionary).is_empty():
				md.append("")
				md.append("Settings: " + ", ".join((e.properties as Dictionary).keys().map(func(k: String) -> String: return "`%s` (default `%s`)" % [k, JSON.stringify(e.properties[k])])) + ".")
	md.append("")
	md.append("## Clip settings")
	md.append("")
	md.append("Play Clip, Loop Clip, Random Clip and Clip Sequence keep non-destructive settings per clip in their `clip_settings` setting: a Dictionary keyed by clip path. Each entry may set `start` and `end` (trim, seconds on the file's own timeline; `end` 0 is the clip's end), `fade_in` and `fade_out` (ms), `fade_curve` (`equal_power` or `linear`), `gain_db`, `normalize` (peak to 0 dBFS, before gain), `reverse`, and the loop region `loop_start`, `loop_end` (seconds) with `loop_crossfade` (ms, the seam). Missing keys mean \"unchanged\", so old graphs play exactly as before.")
	md.append("")
	md.append("Settings are applied when the graph is built: each edited clip becomes its own prepared variant, so playback costs nothing extra. Settings on Play Clip or Loop Clip replace the source node's settings for that clip. Loop Clip loops the loop region (frames before it play once as an intro); Play Clip in `loop` mode plays the intro, loops the region until Stop, finishes the current pass, then plays the tail after the loop end and fires Ended. The seam blends (equal power) the last `loop_crossfade` ms before the loop end into the frames after the loop start, so one repeat lasts loop end − loop start − seam. In the editor, Details → Edit clip opens the clip editor (drag handles, numeric fields, snap to zero crossings, audition).")
	var f := FileAccess.open("res://../docs/nodes.md", FileAccess.WRITE)
	f.store_string("\n".join(md) + "\n")
	print("wrote docs/nodes.md: %d nodes" % catalog.size())
	quit()


func _num(v: float) -> String:
	return str(int(v)) if v == floorf(v) else "%.3f" % v
