extends WGTest
## Live Link's pairing code. With lan on, a client on another machine has to
## prove it knows it before anything is answered; the code itself is never sent. WAVEGRAPH_LIVE_PAIR_LOCAL=1 asks clients
## on this machine too, so the test needs no other machine and opens no port to
## the network.

const PORT := 9891


func _ready() -> void:
	test_name = "STEP64"
	await _run()
	OS.set_environment("WAVEGRAPH_LIVE_PAIR_LOCAL", "")
	WaveGraph.set_live_link_pairing_code("")
	WaveGraph.live_link_listen(0)
	finish()


func _run() -> void:
	check("no code by default", WaveGraph.get_live_link_pairing_code() == "")
	check("listens without a code", WaveGraph.live_link_listen(PORT) == OK and WaveGraph.get_live_link_pairing_code() == "")
	var c := await _open()
	check("full hello on this machine", c.hello.has("project") and not c.hello.has("pairing"), str(c.hello))
	c = await _open()
	c.peer.put_data("GET / HTTP/1.1\r\n\r\n".to_utf8_buffer())
	check("a browser is dropped", await _closed(c))

	OS.set_environment("WAVEGRAPH_LIVE_PAIR_LOCAL", "1")
	WaveGraph.live_link_listen(PORT)
	var first := WaveGraph.get_live_link_pairing_code()
	check("a code of eight", first.length() == 8, first)
	WaveGraph.live_link_listen(PORT)
	check("a new one each time", WaveGraph.get_live_link_pairing_code() != first)
	WaveGraph.set_live_link_pairing_code("abc")
	WaveGraph.live_link_listen(PORT)
	check("a short one isn't used", WaveGraph.get_live_link_pairing_code().length() == 8)
	WaveGraph.set_live_link_pairing_code("Rain-2468")
	WaveGraph.live_link_listen(PORT)
	check("the game's own code", WaveGraph.get_live_link_pairing_code() == "RAIN2468", WaveGraph.get_live_link_pairing_code())

	c = await _open()
	check("a stranger's hello says only that", c.hello.get("pairing") == true and int(c.hello.get("protocol", 0)) == 1 and not c.hello.has("project") and not c.hello.has("host") and not c.hello.has("pid"), str(c.hello))
	check("with a salt and a nonce, not the code", str(c.hello.get("salt")).length() == 32 and str(c.hello.get("nonce")).length() == 32 and not JSON.stringify(c.hello).contains("RAIN"), str(c.hello))
	var nonce_before: String = c.hello.get("nonce", "")
	var r := await _ask(c, {"op": "graphs", "id": 1})
	check("nothing before the code", r.get("ok") == false and r.get("pairing") == true and not r.has("graphs"), str(r))
	check("and the door closes", await _closed(c))

	c = await _open()
	check("a nonce per connection", c.hello.get("nonce") != nonce_before)
	var key := _key("RAIN2468", c.hello.salt)
	var good := _hello(key, c)
	good.id = 2
	r = await _ask(c, good)
	check("proof of the code opens it", r.get("ok") == true and r.has("project") and int(r.get("id")) == 2, str(r))
	check("and the game proves it knows it too", r.get("proof") == _proof(key, "game", c.hello.nonce, good.nonce), str(r.get("proof")))
	var again := await _open()
	r = await _ask(again, good)
	check("the same proof is worth nothing on another connection", r.get("ok") == false, str(r))
	again = await _open()
	r = await _ask(again, {"op": "hello", "protocol": 1, "token": "RAIN2468"})
	check("nor is the code sent as it is", r.get("ok") == false and r.get("pairing") == true, str(r))
	r = await _ask(c, {"op": "graphs", "id": 3})
	check("then it answers", r.get("ok") == true, str(r))
	r = await _ask(c, {"op": "flag_watch", "id": 4})
	check("flags too", r.get("ok") == true, str(r))

	var long_line := await _open()
	long_line.peer.put_data("x".repeat(20000).to_utf8_buffer())
	check("a long line from a stranger is dropped", await _closed(long_line))

	for i in 10: # one was wrong already
		var w := await _open()
		r = await _ask(w, _hello(("wrong%d" % i).to_utf8_buffer(), w))
		if i == 0:
			check("a wrong code is refused", r.get("ok") == false and r.get("pairing") == true, str(r))
		await _closed(w)
	var late := await _open()
	r = await _ask(late, _hello(key, late))
	check("ten wrong ones close pairing for a minute", r.get("ok") == false and str(r.get("error")).contains("minute"), str(r))
	r = await _ask(c, {"op": "ping", "id": 5})
	check("a paired client stays", r.get("ok") == true, str(r))


func _hmac(p_key: PackedByteArray, p_text: PackedByteArray) -> PackedByteArray:
	var h := HMACContext.new()
	h.start(HashingContext.HASH_SHA256, p_key)
	h.update(p_text)
	return h.finish()


## PBKDF2-HMAC-SHA256, 100000 rounds, one block.
func _key(p_code: String, p_salt: String) -> PackedByteArray:
	var code := p_code.to_utf8_buffer()
	var u := _hmac(code, p_salt.to_utf8_buffer() + PackedByteArray([0, 0, 0, 1]))
	var words := u.to_int64_array()
	for i in 99999:
		u = _hmac(code, u)
		var w := u.to_int64_array()
		for k in 4:
			words[k] ^= w[k]
	return words.to_byte_array()


func _proof(p_key: PackedByteArray, p_who: String, p_game: String, p_client: String) -> String:
	return _hmac(p_key, ("wavegraph-live %s %s %s" % [p_who, p_game, p_client]).to_utf8_buffer()).hex_encode()


func _hello(p_key: PackedByteArray, p_c: Conn) -> Dictionary:
	var nonce := Crypto.new().generate_random_bytes(16).hex_encode()
	return {"op": "hello", "protocol": 1, "nonce": nonce, "proof": _proof(p_key, "client", str(p_c.hello.get("nonce")), nonce)}


class Conn:
	var peer := StreamPeerTCP.new()
	var inbox := ""
	var hello := {}


func _open() -> Conn:
	var c := Conn.new()
	c.peer.connect_to_host("127.0.0.1", WaveGraph.get_live_link_port())
	c.hello = await _read(c)
	return c


func _ask(p_c: Conn, p_message: Dictionary) -> Dictionary:
	p_c.peer.put_data((JSON.stringify(p_message) + "\n").to_utf8_buffer())
	return await _read(p_c)


func _read(p_c: Conn) -> Dictionary:
	var deadline := Time.get_ticks_msec() + 5000
	while Time.get_ticks_msec() < deadline:
		p_c.peer.poll()
		var n := p_c.peer.get_available_bytes()
		if n > 0:
			p_c.inbox += p_c.peer.get_utf8_string(n)
		var nl := p_c.inbox.find("\n")
		if nl >= 0:
			var parsed = JSON.parse_string(p_c.inbox.substr(0, nl))
			p_c.inbox = p_c.inbox.substr(nl + 1)
			return parsed if parsed is Dictionary else {}
		await get_tree().process_frame
	return {}


func _closed(p_c: Conn) -> bool:
	var deadline := Time.get_ticks_msec() + 3000
	while Time.get_ticks_msec() < deadline:
		p_c.peer.poll()
		if p_c.peer.get_status() != StreamPeerTCP.STATUS_CONNECTED:
			return true
		await get_tree().process_frame
	return false
