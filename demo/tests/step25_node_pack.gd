extends WGTest
## Node packs: nodes added by another GDExtension through the C SDK
## (src/sdk/wavegraph_sdk.h). Always checks the core catalog. Checks the MIT
## test pack (tools/test_pack, built by `scons testpack=yes` into
## addons/wavegraph_testpack) when it's built; CI (WAVEGRAPH_CI=1) requires
## it. Checks the WaveGraph Pro pack when it's installed in this project
## (addons/wavegraph_pro).

const CORE_NODES := 63 # + Global State, Global Parameter, Propagation, Early Reflections, MIDI Note, MIDI CC, Output Port
const IR := "res://tests/fixtures/ir_two_taps.wav"
const CLICK := "res://tests/fixtures/click_2ms.wav"
const LOOP := "res://tests/fixtures/tone_loop_317hz.wav"
var rate := 44100.0


func _ready() -> void:
	test_name = "STEP25"
	rate = AudioServer.get_mix_rate()
	var packs := WaveGraph.get_node_packs()
	var core := WaveGraph.get_node_catalog().filter(func(e: Dictionary) -> bool: return e.get("pack", "") == "")
	check("the core catalog has all %d free nodes" % CORE_NODES, core.size() == CORE_NODES, "%d core nodes; packs: %s" % [core.size(), packs])
	_test_pack(packs)
	var pro := packs.filter(func(p: Dictionary) -> bool: return p.name == "WaveGraph Pro")
	if pro.is_empty():
		print("STEP25 note: WaveGraph Pro isn't installed; Pro checks skipped")
		finish()
		return
	check("the Pro pack is loaded (3 nodes in 1.0, more later)", pro[0].nodes >= 3, str(pro))
	var ids := {}
	for e: Dictionary in WaveGraph.get_node_catalog():
		ids[e.id] = e
	check("its nodes are in the catalog, marked with the pack", ids.has("pro_convolver") and ids.pro_convolver.pack == "WaveGraph Pro" and ids.has("pro_granular") and ids.has("pro_multiband"))
	check("clip properties are listed for the editor", Array(ids.pro_convolver.clip_properties) == ["ir"], str(ids.pro_convolver.clip_properties))
	print("STEP25 note: WaveGraph Pro has %d nodes" % pro[0].nodes)
	if pro[0].nodes >= 12: # packs with the physical models
		var physical := ["pro_modal_impact", "pro_scrape_roll", "pro_string", "pro_whoosh"]
		check("the physical-model nodes are in the catalog", physical.all(func(id: String) -> bool: return ids.has(id) and ids[id].pack == "WaveGraph Pro"),
			str(physical.filter(func(id: String) -> bool: return not ids.has(id))))
	_convolver()
	_granular()
	_multiband()
	finish()


## The MIT test pack: its two nodes load, compile and render; a pack claiming
## another SDK version is refused.
func _test_pack(packs: Array) -> void:
	var test := packs.filter(func(p: Dictionary) -> bool: return p.name == "WaveGraph Test Pack")
	if test.is_empty():
		var hint := "build it with `scons testpack=yes` (tools/test_pack)"
		if on_ci():
			check("the test node pack is loaded", false, hint)
		else:
			print("STEP25 note: the test node pack isn't built; %s. Pack loader checks skipped." % hint)
		return
	check("the test pack is loaded with its 2 nodes", test[0].nodes == 2 and test[0].version == "1.0", str(test))
	var ids := {}
	for e: Dictionary in WaveGraph.get_node_catalog():
		ids[e.id] = e
	check("its nodes are in the catalog, marked with the pack", ids.has("testpack_gain") and ids.testpack_gain.pack == "WaveGraph Test Pack"
		and ids.has("testpack_impulse") and ids.testpack_impulse.pack == "WaveGraph Test Pack")
	check("default properties come from the pack's JSON", ids.has("testpack_impulse") and is_equal_approx(float(ids.testpack_impulse.properties.get("level", 0.0)), 1.0),
		str(ids.get("testpack_impulse", {}).get("properties", {})))
	check("a pack built for another SDK version is refused",
		not ids.has("testpack_bad_abi") and packs.all(func(p: Dictionary) -> bool: return not String(p.name).contains("bad ABI")), str(packs))

	var g := _graph([["on_play", {}], ["testpack_impulse", {"level": 0.8}], ["testpack_gain", {"gain": 0.5}], ["output", {}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, "audio", 3, "audio"]])
	check("a graph of pack nodes compiles", g.compile(), str(g.get_diagnostics()))
	var f := g.render_voice({}, int(rate * 1.0))
	var p := peak(f)
	check("pack nodes render: one impulse at Level x Gain", absf(p - 0.4) < 0.01, "peak %.4f" % p)
	check("the voice ends once the pack nodes are idle", f.size() > 0 and f.size() < int(rate * 0.5), "%d frames" % f.size())
	check("pack nodes render the same every time", g.render_voice({}, int(rate * 1.0)) == f)


func _graph(nodes: Array, wires: Array) -> WaveGraph:
	var g := WaveGraph.new()
	var list := []
	for n in nodes:
		var id := g.add_node(n[0], Vector2.ZERO)
		for k in n[1]:
			g.set_node_property(id, k, n[1][k])
		list.append(id)
	for w in wires:
		var err := g.connect_pins(list[w[0]], w[1], list[w[2]], w[3])
		assert(err == "", "%s: %s" % [w, err])
	return g


func _onsets(f: PackedVector2Array, threshold: float) -> Array:
	var out := []
	var quiet := 1000
	for i in f.size():
		if absf(f[i].x) > threshold and quiet > 200:
			out.append([i, absf(f[i].x)])
			quiet = 0
		elif absf(f[i].x) <= threshold:
			quiet += 1
	return out


func _convolver() -> void:
	var g := _graph([["on_play", {}], ["clip_sequence", {"clips": [CLICK]}], ["play_clip", {}], ["pro_convolver", {"ir": IR, "mix": 1.0}], ["output", {}]],
		[[0, "fire", 1, "next"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [2, "audio", 3, "audio"], [3, "audio", 4, "audio"]])
	check("a convolution graph compiles (the IR is prepared ahead)", g.compile(), str(g.get_diagnostics()))
	check("the IR counts as a dependency for export", Array(g.get_clip_paths()).has(IR))
	var t0 := Time.get_ticks_usec()
	var f := g.render_voice({}, int(rate * 1.0))
	var us := float(Time.get_ticks_usec() - t0) / (f.size() / rate)
	var hits := _onsets(f, 0.05)
	check("the click comes back after one partition (256 frames)", hits.size() >= 1 and absi(hits[0][0] - 256) <= 8, str(hits))
	check("with the IR's echo 100 ms later", hits.size() == 2 and absi(hits[1][0] - hits[0][0] - int(rate * 0.1)) <= 4, str(hits))
	var ratio := 0.0
	if hits.size() == 2:
		ratio = _peak_near(f, hits[1][0]) / maxf(_peak_near(f, hits[0][0]), 1e-6)
	check("at half the level, as in the IR", absf(ratio - 0.5) < 0.08, "%.2f" % ratio)
	check("the voice ends after the IR has rung out", f.size() < int(rate * 1.0) and f.size() > int(rate * 0.25), "%.3f s" % (f.size() / rate))
	print("STEP25 BASELINE convolver (0.25 s IR) %.0f us per second" % us)


func _peak_near(f: PackedVector2Array, at: int) -> float:
	var p := 0.0
	for i in range(at, mini(at + 200, f.size())):
		p = maxf(p, absf(f[i].x))
	return p


func _granular() -> void:
	for semis in [0.0, 12.0]:
		var g := _graph([["on_play", {}], ["clip_sequence", {"clips": [LOOP]}], ["pro_granular", {"size": 60.0, "density": 40.0, "pitch": semis, "spray": 0.0}],
				["trigger_delay", {"time": 500.0}], ["output", {}]],
			[[0, "fire", 1, "next"], [1, "picked", 2, "play"], [1, "clip", 2, "clip"], [0, "fire", 3, "trigger"], [3, "fire", 2, "stop"], [2, "audio", 4, "audio"]])
		var f := g.render_voice({}, int(rate * 2.0))
		var hz := WGTest.measure_frequency(f, 0, int(rate * 0.1), int(rate * 0.45), rate)
		var want := 317.0 * pow(2.0, semis / 12.0)
		check("granular keeps the source pitch (%+.0f st)" % semis, absf(hz - want) < want * 0.06, "%.0f Hz, want %.0f" % [hz, want])
		check("granular ends once its last grain does", f.size() > int(rate * 0.5) and f.size() < int(rate * 0.6), "%.3f s" % (f.size() / rate))


func _multiband() -> void:
	for hz in [80.0, 1000.0, 9000.0]:
		var g := _graph([["on_play", {}], ["oscillator", {"frequency": hz, "level": 0.5}], ["pro_multiband", {"threshold": 0.0, "ratio": 1.0}], ["output", {}]],
			[[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, "audio", 3, "audio"]])
		var f := g.render_voice({}, int(rate * 0.5))
		var p := 0.0
		for i in range(int(rate * 0.2), f.size()):
			p = maxf(p, absf(f[i].x))
		check("multiband bands sum flat at %d Hz" % hz, absf(linear_to_db(p / 0.5)) < 1.0, "%.2f dB" % linear_to_db(p / 0.5))
	var c := _graph([["on_play", {}], ["oscillator", {"frequency": 1000.0, "level": 1.0}], ["pro_multiband", {"threshold": -30.0, "ratio": 10.0}], ["output", {}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, "audio", 3, "audio"]])
	var cf := c.render_voice({}, int(rate * 0.5))
	var cp := 0.0
	for i in range(int(rate * 0.3), cf.size()):
		cp = maxf(cp, absf(cf[i].x))
	check("and compresses a loud band", linear_to_db(cp) < -20.0, "%.1f dB" % linear_to_db(cp))
