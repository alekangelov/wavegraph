extends WGTest
## The SDK sample pack (examples/sample_pack): a node pack built without
## godot-cpp, as one library that is both a GDExtension and the pack WaveGraph
## Studio and wgtool load. Build it into this project with
##   cmake -S examples/sample_pack -B build/sample_pack -DSAMPLE_PACK_OUT=<repo>/demo/addons/wavegraph_sample_pack
##   cmake --build build/sample_pack
## Its nodes must render the same bits here as in WaveGraph Studio and
## `wgtool --pack ... render` (the hashes below). A graph that uses a pack
## this project doesn't have keeps its data byte for byte.

const GRAPH := "res://tests/fixtures/sample_pack_demo.wavegraph"
const SEED := 1234
## SHA-256 of 1 s of the fixture graph (stereo float32, zero-padded) rendered
## by `wgtool --pack <sample pack> render --rate R --seconds 1 --seed 1234 --bits 32`.
const EXPECTED := {
	44100: "89359cace92a58a48945d6c23b5afac9ad00fa34e9ce7df0a24482a1c3633b3d",
	48000: "1410bf26e13274b437b19fd10901f1fff05e1bca8d49417f6f61254b157f5e5b",
}


func _ready() -> void:
	test_name = "STEP55"
	var text := FileAccess.get_file_as_string(GRAPH)
	check("the fixture graph reads", text != "")
	var packs := WaveGraph.get_node_packs().filter(func(p: Dictionary) -> bool: return p.name == "WaveGraph SDK Sample")
	if packs.is_empty():
		_missing_pack(text)
		var hint := "build examples/sample_pack into addons/wavegraph_sample_pack"
		if on_ci():
			check("the SDK sample pack is loaded", false, hint)
		else:
			print("STEP55 note: the SDK sample pack isn't built; %s. Render checks skipped." % hint)
		finish()
		return
	check("the sample pack is loaded with its 2 nodes", packs[0].nodes == 2 and packs[0].version == "1.0.0", str(packs))
	var ids := {}
	for e: Dictionary in WaveGraph.get_node_catalog():
		ids[e.id] = e
	check("its nodes are in the catalog, marked with the pack", ids.has("sample_chirp") and ids.sample_chirp.pack == "WaveGraph SDK Sample"
		and ids.has("sample_bitcrush") and ids.sample_bitcrush.pack == "WaveGraph SDK Sample")
	var g := WaveGraph.new()
	check("the sample graph loads", g.from_text(text) == OK)
	check("the sample graph compiles", g.compile(), str(g.get_diagnostics()))
	check("it saves back byte for byte", g.to_text() == text)
	var rate := int(AudioServer.get_mix_rate())
	var frames := rate # 1 s
	var a := g.render_voice({}, frames, [], SEED)
	check("the chirp plays and ends on its own", a.size() > rate / 2 and a.size() < frames and peak(a) > 0.3, "%d frames, peak %.3f" % [a.size(), peak(a)])
	check("same seed, same samples", g.render_voice({}, frames, [], SEED) == a)
	check("another seed detunes it", g.render_voice({}, frames, [], SEED + 1) != a)
	var bytes := a.to_byte_array()
	bytes.resize(frames * 8)
	var ctx := HashingContext.new()
	ctx.start(HashingContext.HASH_SHA256)
	ctx.update(bytes)
	var hash := ctx.finish().hex_encode()
	print("STEP55 hash %d %s" % [rate, hash])
	if EXPECTED.has(rate):
		check("the same bits as WaveGraph Studio and wgtool render", hash == EXPECTED[rate], "%s at %d Hz" % [hash, rate])
	finish()


## Without the pack: the graph's pack nodes are unknown, it can't play, and
## its text survives a load and save unchanged.
func _missing_pack(text: String) -> void:
	var g := WaveGraph.new()
	check("a graph with a missing pack's nodes loads", g.from_text(text) == OK)
	check("it can't play, and says which nodes are unknown", not g.compile() and str(g.get_diagnostics()).contains("sample_chirp"), str(g.get_diagnostics()))
	check("it saves back byte for byte", g.to_text() == text)
