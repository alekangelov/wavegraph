extends WGTest
## Runtime pass: silence skipping and sleeping voices never change the sound.
## Nodes whose inputs are silent skip their DSP, effects rest once their tails
## have died away, and a voice where every node rests skips whole blocks.
## Renders must stay identical across block sizes, and identical to a render
## with the editor's inspection on (which keeps voices from sleeping).

const HIT := "res://tests/fixtures/music/hit.wav"
const LOOP := "res://tests/fixtures/tone_loop_317hz.wav"


func _ready() -> void:
	test_name = "STEP40"
	var rate := AudioServer.get_mix_rate()
	_chain(rate)
	_unpitched(rate)
	_sleeping_lfo(rate)
	finish()


func _graph(nodes: Array, wires: Array) -> WaveGraph:
	var g := WaveGraph.new()
	var ids := []
	for n in nodes:
		var id := g.add_node(n[0], Vector2(ids.size() * 200, 0))
		for k in n[1]:
			g.set_node_property(id, k, n[1][k])
		ids.append(id)
	for w in wires:
		var err := g.connect_pins(ids[w[0]], w[1], ids[w[2]], w[3])
		assert(err == "", "wire %s: %s" % [w, err])
	g.random_seed = 11
	return g


func _render(g: WaveGraph, frames: int, block := 256, inspect := false) -> PackedVector2Array:
	g.block_size = block
	g.set_inspect(inspect)
	return g.render_voice({}, frames, [], 5)


## Hits through a long effect chain, with silence (and resting effects) between them.
func _chain(rate: float) -> void:
	var fx := [
		["gain", {"gain": 0.8}], ["delay", {"time": 120.0, "feedback": 0.4, "mix": 0.4}], ["chorus", {}], ["phaser", {}],
		["filter", {"cutoff": 3000.0}], ["eq", {"low_gain": 4.0}], ["compressor", {"threshold": -20.0, "ratio": 4.0}],
		["reverb", {"room": 0.4, "mix": 0.3}], ["pitch_shift", {"pitch": 3.0}], ["flanger", {}], ["tremolo", {}],
		["distortion", {"drive": 6.0}], ["width", {"width": 1.3}], ["pan", {"pan": 0.2}], ["limiter", {"ceiling": -1.0}],
	]
	var nodes := [["on_play", {}], ["trigger_repeat", {"interval": 2500.0, "count": 3}], ["random_clip", {"sets": [{"clips": [HIT]}]}],
		["play_clip", {"pitch": 0.5}]]
	var wires := [[0, "fire", 1, "start"], [1, "fire", 2, "pick"], [2, "picked", 3, "play"], [2, "clip", 3, "clip"]]
	for k in fx.size():
		nodes.append(fx[k])
		wires.append([nodes.size() - 2, "audio", nodes.size() - 1, "audio"])
	nodes.append(["output", {"hold": true}])
	wires.append([nodes.size() - 2, "audio", nodes.size() - 1, "audio"])
	var g := _graph(nodes, wires)
	check("chain compiles", g.compile(), str(g.get_diagnostics()))
	var frames := int(rate * 12.0)
	var ref := _render(g, frames)
	check("the chain renders", ref.size() == frames, str(ref.size()))
	var peak := 0.0
	for f in ref:
		peak = maxf(peak, maxf(absf(f.x), absf(f.y)))
	check("the chain makes sound", peak > 0.05, str(peak))
	for b in [64, 128]:
		check("identical at block size %d" % b, _render(g, frames, b) == ref)
	check("identical with inspection on (voices never sleep)", _render(g, frames, 256, true) == ref)
	# After the last hit (at 5 s) every tail dies away and the held voice rests in exact silence.
	var tail_zero := true
	for i in range(int(rate * 11.0), frames):
		if ref[i] != Vector2.ZERO:
			tail_zero = false
			break
	check("silence after the tails is exact", tail_zero)


## Unpitched clips at the mix rate are copied; pitched ones interpolated two frames at a time.
func _unpitched(rate: float) -> void:
	for pitch in [0.0, 0.37, -5.0]:
		var g := _graph([["on_play", {}], ["random_clip", {"sets": [{"clips": [LOOP]}]}], ["play_clip", {}], ["output", {}]],
			[[0, "fire", 1, "pick"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"]])
		g.set_node_property(g.get_node_ids()[2], "pitch", pitch)
		check("clip graph compiles (pitch %s)" % pitch, g.compile())
		var a := _render(g, int(rate * 1.5))
		check("clip at pitch %s plays" % pitch, a.size() > int(rate * 0.3), str(a.size()))
		check("clip at pitch %s: block sizes 64 and 256 match" % pitch, _render(g, int(rate * 1.5), 64) == a)


## A silent input still moves an LFO-driven effect's phase: a Tremolo after a
## gap sounds exactly as if it had been processing silence all along.
func _sleeping_lfo(rate: float) -> void:
	var g := _graph([["on_play", {}], ["trigger_repeat", {"interval": 700.0, "count": 3}], ["random_clip", {"sets": [{"clips": [HIT]}]}],
		["play_clip", {}], ["tremolo", {"rate": 3.3, "depth": 1.0}], ["output", {"hold": true}]],
		[[0, "fire", 1, "start"], [1, "fire", 2, "pick"], [2, "picked", 3, "play"], [2, "clip", 3, "clip"], [3, "audio", 4, "audio"],
		[4, "audio", 5, "audio"]])
	check("tremolo graph compiles", g.compile())
	var ref := _render(g, int(rate * 3.0))
	check("tremolo: identical with inspection on", _render(g, int(rate * 3.0), 256, true) == ref)
	check("tremolo: identical at block size 64", _render(g, int(rate * 3.0), 64) == ref)
