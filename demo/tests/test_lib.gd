class_name WGTest
extends Node
## Shared helpers for the WaveGraph test scenes. Each test scene extends this,
## calls check() for every assertion and finish() once at the end. The process
## exits with code 0 when everything passed and 1 otherwise, so a script can
## run every test headless and read the exit codes.

## The starter graphs (tests/fixtures/templates/<id>.wavegraph).
const TEMPLATES := [
	{"id": "footsteps"},
	{"id": "gun"},
	{"id": "ui_kit"},
	{"id": "engine"},
	{"id": "ambience"},
	{"id": "laser"},
]

var test_name := "TEST"
var _failures := 0
var _checks := 0


func check(label: String, ok: bool, detail := "") -> bool:
	_checks += 1
	if not ok:
		_failures += 1
	var line := "%s %s: %s" % [test_name, label, "ok" if ok else "FAILED"]
	if detail != "":
		line += "  (" + detail + ")"
	print(line)
	return ok


func finish() -> void:
	var ok := _failures == 0 and _checks > 0
	print("%s RESULT: %s (%d checks, %d failed, mix_rate %d)" % [test_name, "PASS" if ok else "FAIL", _checks, _failures, AudioServer.get_mix_rate()])
	# Stop every player still playing (the test's, or one an editor panel
	# owns) so the audio thread isn't mixing a WaveGraph playback while the
	# extension unloads at exit.
	_stop_players(get_tree().root)
	get_tree().quit(0 if ok else 1)


static func _stop_players(node: Node) -> void:
	if node is AudioStreamPlayer or node is AudioStreamPlayer2D or node is AudioStreamPlayer3D:
		node.call("stop")
	for child in node.get_children():
		_stop_players(child)


## True on shared CI runners (WAVEGRAPH_CI=1, set by .github/workflows/build.yml),
## where other jobs steal the CPU and timing checks would be flaky.
## A fresh copy of a starter graph, or null.
static func template(id: String) -> WaveGraph:
	var text := FileAccess.get_file_as_string("res://tests/fixtures/templates/%s.wavegraph" % id)
	if text == "":
		return null
	var g := WaveGraph.new()
	if g.from_text(text) != OK:
		return null
	return g


static func on_ci() -> bool:
	return OS.get_environment("WAVEGRAPH_CI") == "1"


## A time budget: as given locally, four times wider on CI.
static func time_budget(budget: float) -> float:
	return budget * (4.0 if on_ci() else 1.0)


## A timing check (cost, latency, worst callback). Strict locally. On CI the
## budget is four times wider, or with `warn_only_on_ci` an overrun only
## prints a BASELINE warning: a single preempted callback on a shared runner
## says nothing about the code.
func check_time(label: String, measured: float, budget: float, detail := "", warn_only_on_ci := false) -> bool:
	if not on_ci():
		return check(label, measured < budget, detail)
	if warn_only_on_ci:
		if measured >= budget:
			print("%s BASELINE timing warning (CI, not a failure): %s: %.1f over budget %.1f  (%s)" % [test_name, label, measured, budget, detail])
		return check(label + " (CI: warning only)", true, detail)
	return check(label + " (CI: budget x4)", measured < time_budget(budget), detail)


func wait_seconds(seconds: float) -> void:
	await get_tree().create_timer(seconds).timeout


## Positive-going zero crossings per second over a slice of one channel.
static func measure_frequency(frames: PackedVector2Array, channel: int, from_frame: int, to_frame: int, rate: float) -> float:
	var crossings := 0
	var prev := frames[from_frame][channel]
	for i in range(from_frame + 1, to_frame):
		var v: float = frames[i][channel]
		if prev <= 0.0 and v > 0.0:
			crossings += 1
		prev = v
	return crossings * rate / float(to_frame - from_frame)


static func peak(frames: PackedVector2Array) -> float:
	var p := 0.0
	for f in frames:
		p = maxf(p, maxf(absf(f.x), absf(f.y)))
	return p


static func render(stream: AudioStream, frames: int, rate_scale := 1.0) -> PackedVector2Array:
	var pb := stream.instantiate_playback()
	pb.start(0.0)
	var out := PackedVector2Array()
	while out.size() < frames:
		var chunk := pb.mix_audio(rate_scale, mini(4096, frames - out.size()))
		out.append_array(chunk)
		if chunk.is_empty() or not pb.is_playing():
			break
	return out
