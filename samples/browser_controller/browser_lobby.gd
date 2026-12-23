extends RefCounted

# A single local page and same-origin WebRTC signalling endpoint. The URL
# identifies a lobby, never a player. Authorise the channel in the game.
const MAX_HTTP := 16384
const MAX_CLIENTS := 6
var server := TCPServer.new()
var requests := {}
var host := ""
var path := ""
var page := PackedByteArray()
var next_offer := 0

class Channel:
	extends RefCounted
	signal received(message: Dictionary)
	var rtc := WebRTCPeerConnection.new()
	var pipe: WebRTCDataChannel
	var answer := ""
	var candidates := PackedStringArray()
	var address := ""
	var connected := false
	var closed := false
	var timeout := 0
	var allowance := 0
	var reset_at := 0

	func accept(offer: String, ip: String) -> bool:
		address = ip
		timeout = Time.get_ticks_msec() + 15000
		rtc.session_description_created.connect(_description)
		rtc.ice_candidate_created.connect(_candidate)
		pipe = rtc.create_data_channel("controls", {"negotiated": true, "id": 1})
		if not pipe:
			return false
		pipe.write_mode = WebRTCDataChannel.WRITE_MODE_TEXT
		return rtc.set_remote_description("offer", offer) == OK

	func _description(kind: String, sdp: String) -> void:
		if kind == "answer":
			answer = sdp.strip_edges() + "\r\n"

	func _candidate(_mid: String, _index: int, line: String) -> void:
		var parts := line.split(" ")
		if parts.size() >= 8 and parts[4] == address and parts[7] == "host":
			candidates.append("a=" + line.trim_prefix("a=") + "\r\n")

	func response() -> String:
		rtc.poll()
		if answer.is_empty() or candidates.is_empty():
			return ""
		return answer + "".join(candidates) + "a=end-of-candidates\r\n"

	func poll() -> void:
		if closed:
			return
		rtc.poll()
		var now := Time.get_ticks_msec()
		if now > timeout or pipe.get_ready_state() in [WebRTCDataChannel.STATE_CLOSED, WebRTCDataChannel.STATE_CLOSING]:
			close()
			return
		if pipe.get_ready_state() != WebRTCDataChannel.STATE_OPEN:
			return
		connected = true
		if now >= reset_at:
			reset_at = now + 1000
			allowance = 48
		while not closed and pipe.get_available_packet_count():
			var packet := pipe.get_packet()
			allowance -= 1
			if allowance < 0 or packet.size() > 1024 or not pipe.was_string_packet():
				close()
				return
			var parser := JSON.new()
			if parser.parse(packet.get_string_from_utf8()) != OK or not parser.data is Dictionary:
				close()
				return
			timeout = now + 12000
			received.emit(parser.data)

	func send(message: Dictionary) -> void:
		if not connected or closed:
			return
		var data := JSON.stringify(message).to_utf8_buffer()
		if data.size() > 4096 or pipe.get_buffered_amount() > 32768 or pipe.put_packet(data) != OK:
			close()

	func close() -> void:
		if closed:
			return
		closed = true
		connected = false
		for item in received.get_connections():
			received.disconnect(item.callable)
		if pipe:
			pipe.close()
		rtc.close()

static func local_ipv4(ip: String) -> bool:
	if not ip.is_valid_ip_address() or ":" in ip:
		return false
	return ip.begins_with("10.") or ip.begins_with("192.168.") or (ip.begins_with("172.") and int(ip.get_slice(".", 1)) in range(16, 32))

func start(ip: String, port: int, html: String) -> Error:
	stop()
	if not local_ipv4(ip) and ip != "127.0.0.1":
		return ERR_INVALID_PARAMETER
	var error := server.listen(port, ip)
	if error != OK:
		return error
	host = "%s:%d" % [ip, server.get_local_port()]
	path = "/" + Crypto.new().generate_random_bytes(5).hex_encode()
	page = html.to_utf8_buffer()
	return OK

func url() -> String:
	return "http://" + host + path if server.is_listening() else ""

func stop() -> void:
	server.stop()
	for socket in requests.keys():
		_drop(socket)
	page.clear()

func _drop(socket: StreamPeerTCP) -> void:
	var request: Dictionary = requests[socket]
	if request.has("peer"):
		request.peer.close()
	socket.disconnect_from_host()
	requests.erase(socket)

func _reply(req: Dictionary, mime: String, body: PackedByteArray) -> void:
	var header := "HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n"
	header += "Content-Security-Policy: default-src 'none'; connect-src 'self'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src data:; font-src data:; frame-ancestors 'none'; base-uri 'none'; form-action 'none'\r\n"
	req.output = (header + "Content-Type: %s\r\nContent-Length: %d\r\n\r\n" % [mime, body.size()]).to_utf8_buffer()
	req.output.append_array(body)

func _read(socket: StreamPeerTCP, req: Dictionary, room: bool) -> bool:
	var available := socket.get_available_bytes()
	if available <= 0:
		return true
	if req.input.size() + available > MAX_HTTP:
		return false
	var read := socket.get_partial_data(available)
	if read[0] != OK:
		return false
	req.input.append_array(read[1])
	var raw: String = req.input.get_string_from_ascii()
	var end := raw.find("\r\n\r\n")
	if end < 0:
		return true
	var lines := raw.left(end).split("\r\n")
	var headers := {}
	for i in range(1, lines.size()):
		var pair := lines[i].split(":", true, 1)
		if pair.size() != 2:
			return false
		var key := pair[0].strip_edges().to_lower()
		if headers.has(key):
			return false
		headers[key] = pair[1].strip_edges()
	if headers.get("host") != host or headers.has("transfer-encoding"):
		return false
	if lines[0] == "GET " + path + " HTTP/1.1":
		_reply(req, "text/html; charset=utf-8", page)
		return true
	if not room or lines[0] != "POST " + path + " HTTP/1.1" or headers.get("origin") != "http://" + host:
		return false
	if headers.get("content-type") != "application/sdp" or not str(headers.get("content-length", "")).is_valid_int():
		return false
	var length := int(headers["content-length"])
	if length <= 0 or length > 8192:
		return false
	var offer := raw.substr(end + 4)
	if offer.length() < length:
		return true
	# Browser initiates ICE to this interface. Never dial addresses supplied
	# in an HTTP request. No trickle candidates, external STUN or TURN.
	if offer.length() != length or not offer.begins_with("v=0\r\n") or offer.count("\nm=") != 1 or not "\nm=application " in offer or "candidate:" in offer.to_lower():
		return false
	var now := Time.get_ticks_msec()
	if now < next_offer:
		return false
	next_offer = now + 300
	req.peer = Channel.new()
	return req.peer.accept(offer, host.get_slice(":", 0))

# Caller owns returned channels. Closing invitations leaves accepted peers alive.
func poll(room := true) -> Channel:
	if not server.is_listening():
		return null
	var now := Time.get_ticks_msec()
	if server.is_connection_available():
		var incoming := server.take_connection()
		if requests.size() >= MAX_CLIENTS:
			incoming.disconnect_from_host()
		else:
			requests[incoming] = {"deadline": now+8000, "input":PackedByteArray()}
	for socket: StreamPeerTCP in requests.keys():
		var req: Dictionary = requests[socket]
		socket.poll()
		if now >= req.deadline or socket.get_status() != StreamPeerTCP.STATUS_CONNECTED:
			_drop(socket)
		elif req.has("output"):
			var written := socket.put_partial_data(req.output)
			if written[0] != OK:
				_drop(socket)
				continue
			req.output = req.output.slice(written[1])
			if req.output.is_empty():
				var peer: Channel = req.get("peer")
				req.erase("peer")
				_drop(socket)
				if peer:
					if room:
						return peer
					peer.close()
		elif req.has("peer"):
			var answer: String = req.peer.response()
			if answer:
				_reply(req, "application/sdp", answer.to_utf8_buffer())
		elif not _read(socket, req, room):
			_drop(socket)
	return null
