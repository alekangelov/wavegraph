extends WGTest
## Rooms, portals and multichannel output: speaker layouts, VBAP panning
## (unit power per layout), downmix rules, the stereo path bit for bit,
## multichannel renders and the Godot surround bus effect; propagation
## through portals (path length, diffraction), the Propagation and Early
## Reflections nodes offline; a physics scene with WaveGraphRooms, a
## WaveGraphPortal, obstruction and reflections; the global ray budget.

const SPEAKERS := {0: ["L", "R"], 1: ["L", "R", "C", "LFE", "Ls", "Rs"], 2: ["L", "R", "C", "LFE", "Lrs", "Rrs", "Lss", "Rss"],
	3: ["L", "R", "C", "LFE", "Lrs", "Rrs", "Lss", "Rss", "Ltf", "Rtf", "Ltr", "Rtr"]}

var rate := 44100.0
var sp: Object


func _ready() -> void:
	test_name = "STEP44"
	rate = AudioServer.get_mix_rate()
	sp = Engine.get_singleton(&"WaveGraphSpatial")
	WaveGraph.reset_mix_stats()
	_layouts()
	_panning()
	_downmix()
	_multichannel_renders()
	_surround_bus()
	_propagation_math()
	_propagation_node()
	_reflections()
	await _scene()
	await _ray_budget()
	_audit()
	finish()


func _make(nodes: Array, wires: Array) -> WaveGraph:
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
	g.compile()
	return g


## A steady tone through one node (or straight to the Output).
func _tone(node := "", props := {}, out_pin := "audio", freq := 220.0) -> WaveGraph:
	if node == "":
		return _make([["on_play", {}], ["oscillator", {"frequency": freq, "level": 0.5}], ["output", {}]],
			[[0, "fire", 1, "play"], [1, "audio", 2, "audio"]])
	return _make([["on_play", {}], ["oscillator", {"frequency": freq, "level": 0.5}], [node, props], ["output", {}]],
		[[0, "fire", 1, "play"], [1, "audio", 2, "audio"], [2, out_pin, 3, "audio"]])


static func _rms(f: PackedVector2Array, from := 0) -> float:
	var s := 0.0
	for i in range(from, f.size()):
		s += f[i].x * f[i].x + f[i].y * f[i].y
	return sqrt(s / maxf(2.0 * (f.size() - from), 1.0))


static func _db(x: float) -> float:
	return 20.0 * log(maxf(x, 1e-12)) / log(10.0)


static func _sumsq(g: PackedFloat32Array) -> float:
	var s := 0.0
	for x in g:
		s += x * x
	return s


func _layouts() -> void:
	for layout in SPEAKERS:
		check("layout %d has %d channels" % [layout, SPEAKERS[layout].size()], sp.layout_channels(layout) == SPEAKERS[layout].size())
		check("layout %d speaker order" % layout, Array(sp.speaker_names(layout)) == SPEAKERS[layout], str(sp.speaker_names(layout)))
	check("unknown layout", sp.layout_channels(9) == 0)
	check("headless Godot outputs stereo", sp.get_output_layout() == 0 and WaveGraphSurround.output_layout() == 0)


func _panning() -> void:
	# Unit power everywhere, LFE never panned to.
	for layout in SPEAKERS:
		var worst := 0.0
		var lfe := 0.0
		for el in ([0.0] if layout != 3 else [-30.0, 0.0, 20.0, 45.0, 70.0, 90.0]):
			for az in range(-180, 181, 5):
				var g: PackedFloat32Array = sp.pan_gains(layout, float(az), el)
				worst = maxf(worst, absf(_sumsq(g) - 1.0))
				if g.size() > 3 and layout != 0:
					lfe = maxf(lfe, absf(g[3]))
		check("layout %d: unit power at every direction" % layout, worst < 1e-5, str(worst))
		check("layout %d: nothing to the LFE" % layout, lfe == 0.0)
	var g51: PackedFloat32Array = sp.pan_gains(1, 0.0, 0.0)
	check("5.1 ahead is the centre", absf(g51[2] - 1.0) < 1e-5, str(g51))
	var g51r: PackedFloat32Array = sp.pan_gains(1, 110.0, 0.0)
	check("5.1 at 110 is Rs", absf(g51r[5] - 1.0) < 1e-5, str(g51r))
	var g51m: PackedFloat32Array = sp.pan_gains(1, 15.0, 0.0)
	check("5.1 between C and R shares them equally", absf(g51m[2] - g51m[1]) < 1e-4 and absf(g51m[2] - sqrt(0.5)) < 1e-4, str(g51m))
	var g71: PackedFloat32Array = sp.pan_gains(2, -90.0, 0.0)
	check("7.1 at -90 is Lss", absf(g71[6] - 1.0) < 1e-5, str(g71))
	var g714: PackedFloat32Array = sp.pan_gains(3, 45.0, 45.0)
	check("7.1.4 at 45/45 is Rtf", absf(g714[9] - 1.0) < 1e-4, str(g714))
	var top: PackedFloat32Array = sp.pan_gains(3, 0.0, 90.0)
	check("7.1.4 overhead: the four heights equally", absf(top[8] - 0.5) < 1e-4 and absf(top[11] - 0.5) < 1e-4 and top[0] < 1e-4, str(top))
	var below: PackedFloat32Array = sp.pan_gains(3, 30.0, -40.0)
	check("7.1.4 below the horizon folds to it", absf(below[1] - 1.0) < 1e-4, str(below))
	var st: PackedFloat32Array = sp.pan_gains(0, 90.0, 0.0)
	check("stereo hard right at 90", absf(st[1] - 1.0) < 1e-5 and st[0] < 1e-5, str(st))
	var behind: PackedFloat32Array = sp.pan_gains(0, 180.0, 0.0)
	check("stereo folds the rear to the middle", absf(behind[0] - behind[1]) < 1e-5, str(behind))
	var narrow: PackedFloat32Array = sp.pan_gains(2, 0.0, 0.0, 0.0)
	var wide: PackedFloat32Array = sp.pan_gains(2, 0.0, 0.0, 1.0)
	var used_n := 0
	var used_w := 0
	for c in narrow.size():
		used_n += 1 if narrow[c] > 0.01 else 0
		used_w += 1 if wide[c] > 0.01 else 0
	check("spread widens the source at unit power", used_w > used_n and absf(_sumsq(wide) - 1.0) < 1e-5, "%d -> %d speakers" % [used_n, used_w])


func _downmix() -> void:
	var h := sqrt(0.5)
	var m: PackedFloat32Array = sp.downmix_matrix(1, 0) # 5.1 -> stereo, 2 x 6
	var itu := [1.0, 0.0, h, 0.0, h, 0.0, 0.0, 1.0, h, 0.0, 0.0, h]
	var err := 0.0
	for i in 12:
		err = maxf(err, absf(m[i] - itu[i]))
	check("5.1 -> stereo is ITU-R BS.775 (LFE dropped)", m.size() == 12 and err < 1e-6, str(m))
	var big: PackedFloat32Array = sp.downmix_matrix(3, 0) # 2 x 12
	check("7.1.4 -> stereo: Ltf to L at -3 dB", absf(big[8] - h) < 1e-6, str(big[8]))
	check("7.1.4 -> stereo: Lss to L at -6 dB", absf(big[6] - 0.5) < 1e-6, str(big[6]))
	check("7.1.4 -> stereo: Ltr to L at -9 dB", absf(big[10] - h * 0.5) < 1e-6, str(big[10]))
	check("7.1.4 -> stereo: nothing crosses sides", big[1] == 0.0 and big[12 + 0] == 0.0 and big[12 + 8] == 0.0)
	var same: PackedFloat32Array = sp.downmix_matrix(2, 2)
	var ident := true
	for r in 8:
		for c in 8:
			ident = ident and same[r * 8 + c] == (1.0 if r == c else 0.0)
	check("a layout into itself is the identity", ident)
	var up: PackedFloat32Array = sp.downmix_matrix(0, 2) # stereo into 7.1: L/R only
	check("stereo into 7.1 lands on L and R", up.size() == 16 and up[0] == 1.0 and up[2 + 1] == 1.0 and _sumsq(up) == 2.0, str(up))
	# Frames: a centre impulse in 7.1.4 reaches both stereo channels at -3 dB.
	var frame := PackedFloat32Array()
	frame.resize(24)
	frame[2] = 1.0 # frame 0: C
	frame[12 + 4] = 1.0 # frame 1: Lrs
	var down: PackedFloat32Array = sp.downmix(3, 0, frame)
	check("downmixed frames", down.size() == 4 and absf(down[0] - h) < 1e-6 and absf(down[1] - h) < 1e-6 and absf(down[2] - 0.5) < 1e-6 and down[3] == 0.0, str(down))


func _multichannel_renders() -> void:
	var g := _tone()
	var n := 4096
	var legacy: PackedFloat32Array = sp.render_multichannel(g, 0, {}, n, {}, true)
	var bed: PackedFloat32Array = sp.render_multichannel(g, 0, {"mode": 0}, n)
	check("stereo bed through wg_voice_mix_multi is bit-identical to wg_voice_mix", legacy.size() == n * 2 and legacy == bed)
	var energy_stereo := _sumsq(legacy)
	# Positioned in 7.1 at -90: all of it on Lss, same power as the stereo pair.
	var pos: PackedFloat32Array = sp.render_multichannel(g, 2, {"mode": 1, "azimuth": -90.0}, n)
	var ch := PackedFloat32Array()
	ch.resize(8)
	for i in n:
		for c in 8:
			ch[c] += pos[i * 8 + c] * pos[i * 8 + c]
	var total := 0.0
	for c in 8:
		total += ch[c]
	check("7.1 position: the source lands on Lss", ch[6] / total > 0.999, str(ch))
	check("7.1 position: power preserved", absf(total / energy_stereo - 1.0) < 0.01, "%.4f" % (total / energy_stereo))
	check("7.1 position: LFE silent without a send", ch[3] == 0.0)
	var lfe: PackedFloat32Array = sp.render_multichannel(g, 2, {"mode": 1, "azimuth": 0.0, "lfe": 1.0}, 512)
	var lfe_e := 0.0
	for i in 512:
		lfe_e += lfe[i * 8 + 3] * lfe[i * 8 + 3]
	check("LFE send", lfe_e > 0.0)
	var h: PackedFloat32Array = sp.render_multichannel(g, 3, {"mode": 1, "azimuth": -135.0, "elevation": 45.0}, 2048)
	var ltr := 0.0
	var all := 0.0
	for i in 2048:
		for c in 12:
			all += h[i * 12 + c] * h[i * 12 + c]
		ltr += h[i * 12 + 10] * h[i * 12 + 10]
	check("7.1.4 height: the source lands on Ltr", ltr / all > 0.999, "%.4f" % (ltr / all))
	var bed71: PackedFloat32Array = sp.render_multichannel(g, 2, {"mode": 0}, 1024)
	var others := 0.0
	var front := 0.0
	for i in 1024:
		front += bed71[i * 8] * bed71[i * 8] + bed71[i * 8 + 1] * bed71[i * 8 + 1]
		for c in range(2, 8):
			others += bed71[i * 8 + c] * bed71[i * 8 + c]
	check("7.1 bed: L/R on the front pair only", front > 0.0 and others == 0.0)
	# The fold-down of a positioned 5.1 render equals the stereo downmix rule.
	var p51: PackedFloat32Array = sp.render_multichannel(g, 1, {"mode": 1, "azimuth": 110.0}, 512)
	var d51: PackedFloat32Array = sp.downmix(1, 0, p51)
	check("5.1 Rs folds into R at -3 dB", absf(d51[201] - p51[100 * 6 + 5] * sqrt(0.5)) < 1e-6 and absf(d51[200]) < 1e-6)
	var again: PackedFloat32Array = sp.render_multichannel(g, 3, {"mode": 1, "azimuth": 33.0, "elevation": 12.0, "width": 50.0}, 2048)
	var again2: PackedFloat32Array = sp.render_multichannel(g, 3, {"mode": 1, "azimuth": 33.0, "elevation": 12.0, "width": 50.0}, 2048)
	check("multichannel renders are deterministic", again == again2)


func _surround_bus() -> void:
	var g := _tone()
	for layout in [1, 2, 3]:
		var r: Dictionary = WaveGraphSurround.selftest(g, layout, 512)
		check("surround bus %s: every channel pair matches the runtime's mix" % ["", "5.1", "7.1", "7.1.4"][layout], r.ok, str(r))
	var s := WaveGraphSurround.new()
	s.graph = g
	check("surround stream keeps its graph", s.graph == g and s.pan_mode == WaveGraphSurround.PAN_BED)
	var fx := AudioEffectWaveGraphSurround.new()
	check("surround effect defaults to Godot's speaker mode", fx.channel_pairs == 0 and fx.feed == 0)


func _propagation_math() -> void:
	var d0: Vector2 = sp.diffraction_model(0.0)
	var d90: Vector2 = sp.diffraction_model(90.0)
	var d180: Vector2 = sp.diffraction_model(180.0)
	check("diffraction: straight through is free", is_equal_approx(d0.x, 1.0) and is_equal_approx(d0.y, 20000.0), str(d0))
	check("diffraction: 90 degrees is -10 dB, 2.1 kHz", absf(_db(d90.x) + 10.0) < 0.01 and absf(d90.y - 20000.0 * pow(2.0, -3.25)) < 1.0, str(d90))
	check("diffraction: 180 degrees is -20 dB", absf(_db(d180.x) + 20.0) < 0.01, str(d180))
	# Rooms 1 (x < 5) | 2 (5..15) | 3 (x > 15); openings 1 m wide, 2 high, at z = 0.
	var door12 := {"center": Vector3(5, 0, 0), "normal": Vector3(1, 0, 0), "right": Vector3(0, 0, 1), "size": Vector2(1, 2), "rooms": Vector2i(1, 2), "open": 1.0}
	var door23 := {"center": Vector3(15, 0, 0), "normal": Vector3(1, 0, 0), "right": Vector3(0, 0, 1), "size": Vector2(1, 2), "rooms": Vector2i(2, 3), "open": 1.0}
	var portals := [door12, door23]
	var same: Dictionary = sp.solve_propagation(portals, 1, Vector3(0, 0, 0), 1, Vector3(3, 0, 4))
	check("same room: the direct path", same.found and (same.portals as PackedInt32Array).is_empty() and is_equal_approx(same.distance, 5.0))
	var straight: Dictionary = sp.solve_propagation(portals, 1, Vector3(2, 0, 0), 2, Vector3(8, 0, 0))
	check("through an opening in line: no bend, straight distance", straight.found and absf(straight.bend_degrees) < 0.01 and absf(straight.distance - 6.0) < 1e-4 and is_equal_approx(straight.gain, 1.0), str(straight))
	var around: Dictionary = sp.solve_propagation(portals, 1, Vector3(2, 0, -4), 2, Vector3(8, 0, -4))
	var leg := sqrt(9.0 + 3.5 * 3.5)
	var bend := 2.0 * rad_to_deg(atan2(3.5, 3.0))
	check("around an edge: the path is pulled tight to it", around.found and absf(around.distance - 2.0 * leg) < 1e-3 and absf((around.points[0] as Vector3).z + 0.5) < 1e-4, str(around))
	check("around an edge: bend and diffraction", absf(around.bend_degrees - bend) < 0.05 and absf(around.diffraction - bend / 180.0) < 1e-3, "%.3f vs %.3f" % [around.bend_degrees, bend])
	var d: Vector2 = sp.diffraction_model(bend)
	check("around an edge: loss from the diffraction model", absf(around.gain - d.x) < 1e-5 and absf(around.cutoff_hz - d.y) < 0.1)
	var v: Vector3 = around.virtual_position
	check("around an edge: the sound seems to come from the opening, at path distance", absf(v.distance_to(Vector3(8, 0, -4)) - around.distance) < 1e-3 and v.z > -4.0, str(v))
	var two: Dictionary = sp.solve_propagation(portals, 1, Vector3(2, 0, 0), 3, Vector3(18, 0, 0))
	check("two portals in a row", two.found and (two.portals as PackedInt32Array) == PackedInt32Array([0, 1]) and absf(two.distance - 16.0) < 1e-4, str(two))
	var closed := door12.duplicate()
	closed.open = 0.0
	var none: Dictionary = sp.solve_propagation([closed, door23], 1, Vector3(2, 0, 0), 2, Vector3(8, 0, 0))
	check("a closed portal blocks the path", not none.found)
	var half := door12.duplicate()
	half.open = 0.5
	var halfp: Dictionary = sp.solve_propagation([half], 1, Vector3(2, 0, 0), 2, Vector3(8, 0, 0))
	check("a half-open portal halves the path's gain", is_equal_approx(halfp.gain, 0.5))
	# The other way round, the same path.
	var back: Dictionary = sp.solve_propagation(portals, 2, Vector3(8, 0, -4), 1, Vector3(2, 0, -4))
	check("paths are symmetric", absf(back.distance - around.distance) < 1e-4 and absf(back.bend_degrees - around.bend_degrees) < 0.01)
	var max1: Dictionary = sp.solve_propagation(portals, 1, Vector3(2, 0, 0), 3, Vector3(18, 0, 0), 1)
	check("max_portals limits the search", not max1.found)


func _propagation_node() -> void:
	var n := int(rate * 0.6)
	var skip := int(rate * 0.3) # past the hidden inputs' smoothing
	var dry := _tone("propagation")
	check("Propagation compiles", dry.compile(), str(dry.get_diagnostics()))
	var open := _rms(dry.render_voice({"_wg_distance": 5.0, "_wg_path_distance": 5.0}, n), skip)
	var ref := _rms(_tone().render_voice({}, n), skip)
	check("Propagation in the open changes nothing", absf(_db(open) - _db(ref)) < 0.01, "%.3f dB" % (_db(open) - _db(ref)))
	# Through a portal: path twice the distance (-6 dB) and half a turn of
	# bend (-10 dB, low-pass at 2.1 kHz on a 220 Hz tone: about -0.1 dB).
	var through := _rms(dry.render_voice({"_wg_distance": 5.0, "_wg_path_distance": 10.0, "_wg_diffraction": 0.5}, n), skip)
	var want := -6.0206 - 10.0
	check("Propagation: path length and diffraction", absf(_db(through) - _db(ref) - want) < 0.25, "%.2f dB, want %.2f" % [_db(through) - _db(ref), want])
	var occl := _rms(dry.render_voice({"_wg_occlusion": 1.0}, n), skip)
	check("Propagation: full occlusion is -18 dB and muffled", absf(_db(occl) - _db(ref) + 18.6) < 0.5, "%.2f dB" % (_db(occl) - _db(ref)))
	var obst := _rms(dry.render_voice({"_wg_obstruction": 1.0}, n), skip)
	check("Propagation: obstruction lowers the direct sound", absf(_db(obst) - _db(ref) + 9.0) < 0.5, "%.2f dB" % (_db(obst) - _db(ref)))
	var wet := _tone("propagation", {}, "wet")
	var wet_obst := _rms(wet.render_voice({"_wg_obstruction": 1.0}, n), skip)
	var wet_occl := _rms(wet.render_voice({"_wg_occlusion": 1.0}, n), skip)
	check("Propagation: obstruction leaves the wet (reverb) send alone", absf(_db(wet_obst) - _db(ref)) < 0.01, "%.3f dB" % (_db(wet_obst) - _db(ref)))
	check("Propagation: occlusion lowers the wet send too", _db(wet_occl) - _db(ref) < -15.0)
	var bright := _tone("propagation", {}, "audio", 6000.0)
	var b_open := _rms(bright.render_voice({}, n), skip)
	var b_diff := _rms(bright.render_voice({"_wg_diffraction": 0.5}, n), skip)
	check("Propagation: diffraction dulls high frequencies more", _db(b_diff) - _db(b_open) < want + 6.0206 - 3.0, "%.2f dB" % (_db(b_diff) - _db(b_open)))
	var a := dry.render_voice({"_wg_path_distance": 12.0, "_wg_distance": 3.0, "_wg_diffraction": 0.3}, 8192)
	var b := dry.render_voice({"_wg_path_distance": 12.0, "_wg_distance": 3.0, "_wg_diffraction": 0.3}, 8192)
	check("Propagation renders are deterministic", a == b)
	var info := _make([["spatial_info", {}], ["output", {}]], [])
	var outs := (info.get_node_pins(info.get_node_ids()[0]).outputs as Array).map(func(p: Dictionary) -> String: return p.id)
	check("Spatial Info has the room and portal outputs", outs.has("obstruction") and outs.has("diffraction") and outs.has("path_distance") and outs.has("listener_room"), str(outs))


func _reflections() -> void:
	# A 10 x 4 x 8 m room at the origin; listener at the centre facing -z,
	# source 2 m to the right. Hard walls (no absorption).
	var room := {"transform": Transform3D(), "size": Vector3(10, 4, 8), "absorption": PackedFloat32Array([0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0])}
	var taps: PackedFloat32Array = sp.image_source(room, Vector3(2, 0, 0), Transform3D())
	check("image sources: one tap per face", taps.size() == 30, str(taps.size()))
	var found := false
	for i in taps.size() / 5:
		if absf(taps[i * 5 + 2] - 90.0) < 0.01 and absf(taps[i * 5]) > 10.0:
			found = true
			check("image source off the +x wall: delay, gain, direction", absf(taps[i * 5] - 6.0 / 343.0 * 1000.0) < 1e-3 and absf(taps[i * 5 + 1] - 0.25) < 1e-5 and taps[i * 5 + 4] == 20000.0, str(taps.slice(i * 5, i * 5 + 5)))
	check("image source off the +x wall found", found)
	var floor_tap := -1
	for i in taps.size() / 5:
		if taps[i * 5 + 3] < -45.0:
			floor_tap = i
	check("image source off the floor comes from below", floor_tap >= 0 and absf(taps[floor_tap * 5] - (sqrt(20.0) - 2.0) / 343.0 * 1000.0) < 1e-3)
	var soft := room.duplicate()
	var absorb := PackedFloat32Array()
	for f in 6:
		absorb.append_array(PackedFloat32Array([0.02, 0.75, 0.9]))
	soft.absorption = absorb
	var soft_taps: PackedFloat32Array = sp.image_source(soft, Vector3(2, 0, 0), Transform3D())
	check("absorbing surfaces: quieter and duller reflections", absf(soft_taps[1] - taps[1] * 0.5) < 1e-5 and soft_taps[4] < 10000.0, str(soft_taps.slice(0, 5)))
	check("no reflections from outside the room", (sp.image_source(room, Vector3(20, 0, 0), Transform3D()) as PackedFloat32Array).is_empty())

	# The node: one centre tap at 100 ms, half gain, no filtering.
	var slot: int = sp.reflections_acquire()
	check("reflection slot", slot > 0)
	sp.reflections_set(slot, PackedFloat32Array([100.0, 0.5, 0.0, 0.0, 20000.0]))
	var er := _tone("early_reflections", {}, "reflections")
	check("Early Reflections compiles", er.compile(), str(er.get_diagnostics()))
	var n := int(rate * 0.8)
	var out := er.render_voice({"_wg_reflections": slot}, n)
	var before := _rms(out.slice(int(rate * 0.01), int(rate * 0.09)))
	var after := _rms(out, int(rate * 0.4))
	var ref := _rms(_tone().render_voice({}, n), int(rate * 0.4))
	check("Early Reflections: nothing before the tap's delay", before < 1e-6, str(before))
	check("Early Reflections: the tap at its gain, panned centre", absf(after / ref - 0.5 * sqrt(0.5)) < 0.01, "%.4f" % (after / ref))
	var none := _rms(er.render_voice({"_wg_reflections": 0}, n), int(rate * 0.4))
	check("Early Reflections: no slot, no reflections", none == 0.0)
	var mix := _tone("early_reflections", {}, "audio")
	var with_dry := _rms(mix.render_voice({"_wg_reflections": slot}, n), int(rate * 0.4))
	check("Early Reflections: Audio is the dry sound plus the taps", with_dry > ref)
	sp.reflections_release(slot)


func _box(parent: Node, at: Vector3, size: Vector3) -> StaticBody3D:
	var b := StaticBody3D.new()
	var s := CollisionShape3D.new()
	s.shape = BoxShape3D.new()
	(s.shape as BoxShape3D).size = size
	b.add_child(s)
	b.position = at
	parent.add_child(b)
	return b


func _room(parent: Node, zone: int, at: Vector3, size: Vector3) -> WaveGraphRoom:
	var r := WaveGraphRoom.new()
	r.zone = zone
	r.zone_name = "room %d" % zone
	var s := CollisionShape3D.new()
	s.shape = BoxShape3D.new()
	(s.shape as BoxShape3D).size = size
	r.add_child(s)
	r.position = at
	parent.add_child(r)
	return r


func _frames(n: int) -> void:
	for i in n:
		await get_tree().physics_frame


## Two rooms with a doorway between, a portal in it, the source in room 1.
func _scene() -> void:
	var world := Node3D.new()
	add_child(world)
	var cam := Camera3D.new()
	world.add_child(cam)
	cam.make_current()
	cam.position = Vector3(9, 0, -3)
	_room(world, 1, Vector3(0, 0, 0), Vector3(10, 4, 10)) # x -5..5
	_room(world, 2, Vector3(10.5, 0, 0), Vector3(10, 4, 10)) # x 5.5..15.5
	# The wall between (x 5..5.5) with a 1.5 m doorway at z -0.75..0.75.
	_box(world, Vector3(5.25, 0, -2.875), Vector3(0.5, 4, 4.25))
	_box(world, Vector3(5.25, 0, 2.875), Vector3(0.5, 4, 4.25))
	var portal := WaveGraphPortal.new()
	portal.size = Vector2(1.5, 4)
	portal.transform = Transform3D(Basis(Vector3.UP, PI / 2.0), Vector3(5.25, 0, 0))
	world.add_child(portal)
	await get_tree().physics_frame
	check("portal finds the rooms on both sides", portal.get_rooms() == Vector2i(2, 1) or portal.get_rooms() == Vector2i(1, 2), str(portal.get_rooms()))
	var g := _tone("propagation")
	var player := AudioStreamPlayer3D.new()
	player.stream = g
	player.position = Vector3(2, 0, -3)
	world.add_child(player)
	var e := WaveGraphEmitter3D.new()
	e.occlusion_smoothing = 0.001
	e.occlusion_rate_hz = 60.0
	player.add_child(e)
	await get_tree().process_frame
	player.play()
	await _frames(8)
	check("emitter: the source's room and the listener's", e.room == 1 and e.listener_room == 2, "%d %d" % [e.room, e.listener_room])
	check("through the doorway: no occlusion, no obstruction", e.occlusion < 0.02 and e.obstruction < 0.02, "%.3f %.3f" % [e.occlusion, e.obstruction])
	var bend := rad_to_deg(atan2(2.25, 3.25)) + rad_to_deg(atan2(2.25, 3.75))
	check("through the doorway: diffraction around its edge", absf(e.diffraction - bend / 180.0) < 0.01, "%.3f want %.3f" % [e.diffraction, bend / 180.0])
	var path_len := Vector2(3.25, 2.25).length() + Vector2(3.75, 2.25).length()
	check("through the doorway: the longer path", absf(e.distance - 7.0) < 0.01 and absf(e.path_distance - path_len) < 0.02, "%.3f %.3f" % [e.distance, e.path_distance])
	check("through the doorway: heard from the opening", e.azimuth < -110.0 and e.path_points.size() == 1, "%.1f deg" % e.azimuth)
	check("pushed to the player", absf(float(player.get("parameters/_wg_path_distance")) - path_len) < 0.02 and int(player.get("parameters/_wg_listener_room")) == 2)
	check("no reflections across rooms", e.reflection_taps == 0)
	portal.open = 0.0
	await _frames(6)
	check("a closed door: the wall occludes", e.occlusion > 0.95 and e.diffraction < 0.01, "%.3f %.3f" % [e.occlusion, e.diffraction])
	portal.open = 0.5
	await _frames(6)
	check("a half-open door muffles half way", absf(e.occlusion - 0.5) < 0.02, "%.3f" % e.occlusion)
	portal.open = 1.0
	# Same room, a pillar between: obstruction, not occlusion; reflections.
	cam.position = Vector3(-3, 0, -3)
	var pillar := _box(world, Vector3(0, 0, -3), Vector3(1, 4, 1))
	await _frames(6)
	check("same room: a pillar obstructs", e.room == 1 and e.listener_room == 1 and e.obstruction > 0.95 and e.occlusion < 0.02, "%.3f %.3f" % [e.obstruction, e.occlusion])
	check("same room: six early reflections", e.reflection_taps == 6 and int(player.get("parameters/_wg_reflections")) > 0, str(e.reflection_taps))
	pillar.queue_free()
	await _frames(6)
	check("same room in the open: nothing in the way", e.obstruction < 0.02 and e.occlusion < 0.02)
	# Live Link: Studio asks for the snapshot; it fills within a few frames.
	sp.take_live_snapshot()
	await _frames(10)
	var snap: Dictionary = sp.get_live_snapshot()
	check("live snapshot: rooms, portals, emitters, budget", snap.get("rooms", []).size() >= 2 and snap.get("portals", []).size() == 1 and snap.get("emitters", []).size() >= 1 and snap.has("budget"), str(snap.keys()))
	check("live snapshot is JSON", JSON.parse_string(JSON.stringify(snap)) != null)
	player.stop()
	await get_tree().physics_frame
	check("a stopped emitter gives its reflection slot back", e.reflection_taps == 0)
	world.queue_free()
	await get_tree().physics_frame


## 30 emitters at 60 checks a second against 20 rays a frame.
func _ray_budget() -> void:
	var server := WaveGraphAcoustics.get_server(self)
	check("one acoustics scheduler", server != null and server.is_inside_tree())
	var keep := WaveGraphAcoustics.rays_per_frame
	WaveGraphAcoustics.rays_per_frame = 20
	var world := Node3D.new()
	add_child(world)
	var cam := Camera3D.new()
	world.add_child(cam)
	cam.position = Vector3(0, 100, 0)
	cam.make_current()
	var g := _tone()
	var emitters: Array = []
	for i in 30:
		var p := AudioStreamPlayer3D.new()
		p.stream = g
		p.position = Vector3(float(i % 6) * 3.0 - 7.5, 100, -3.0 - float(i / 6) * 3.0)
		world.add_child(p)
		var e := WaveGraphEmitter3D.new()
		e.occlusion_rate_hz = 60.0
		e.propagation = false # 5 rays a check
		e.ray_priority = 10.0 if i == 29 else 1.0 # the farthest, but asks most
		p.add_child(e)
		emitters.append(e)
	await get_tree().process_frame
	for e in emitters:
		e.player.play()
	await _frames(12) # starting voices measured at once; that debt is paid first
	var start: Array = []
	for e in emitters:
		start.append(e.acoustic_checks)
	var worst := 0
	var waited := 0
	for f in 30:
		await get_tree().physics_frame
		worst = maxi(worst, server.rays_last_frame)
		waited += server.deferred_last_frame
	check("the ray budget holds every frame", worst <= 20, "most in a frame: %d" % worst)
	check("the budget is used", worst >= 15, str(worst))
	check("checks that don't fit wait", waited > 0, str(waited))
	var vip: int = emitters[29].acoustic_checks - start[29]
	var others := 0
	for i in 29:
		others += emitters[i].acoustic_checks - start[i]
	check("priority: the weighted emitter is checked most", float(vip) >= 2.0 * float(others) / 29.0, "%d vs %.1f" % [vip, float(others) / 29.0])
	var starved := 0
	for i in 29:
		starved += 1 if emitters[i].acoustic_checks - start[i] == 0 else 0
	check("waiting emitters move up: none starves", starved == 0, str(starved))
	for e in emitters:
		e.player.stop()
	WaveGraphAcoustics.rays_per_frame = keep
	world.queue_free()
	await wait_seconds(0.2)


func _audit() -> void:
	var stats := WaveGraph.get_mix_stats()
	if stats.audit:
		check("zero allocations in the audio path", stats.allocations == 0, str(stats.allocations))
	else:
		print("STEP44 note: not an audit build; allocation count not checked")
