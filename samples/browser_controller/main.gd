extends VBoxContainer

const PAGE := """<!doctype html><meta name="viewport" content="width=device-width">
<button disabled style="width:100%;height:50vh;font-size:2rem">Connecting…</button>
<script type="module">
const rtc=new RTCPeerConnection({iceServers:[]});
const pipe=rtc.createDataChannel('controls',{negotiated:true,id:1});
const button=document.querySelector('button');
pipe.onopen=()=>{button.disabled=false;button.textContent='Tap'};
pipe.onclose=()=>{button.disabled=true;button.textContent='Disconnected'};
button.onclick=()=>pipe.send(JSON.stringify({tap:true}));
const offer=await rtc.createOffer();
await rtc.setLocalDescription(offer);
const response=await fetch(location.pathname,{method:'POST',headers:{'Content-Type':'application/sdp'},body:offer.sdp});
await rtc.setRemoteDescription({type:'answer',sdp:await response.text()});
</script>"""

var lobby := preload("browser_lobby.gd").new()
var controller
var status := Label.new()
var taps := 0
var expires := 0

func _ready() -> void:
	add_child(status)
	status.text = "Connect to a private Wi-Fi network and restart."
	for ip in IP.get_local_addresses():
		if lobby.local_ipv4(ip) and lobby.start(ip, 0, PAGE) == OK:
			status.text = lobby.url()
			var qr := TextureRect.new()
			qr.texture = ImageTexture.create_from_image(preload("qr.gd").encode(lobby.url()))
			qr.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
			qr.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
			qr.custom_minimum_size = Vector2(296, 296)
			add_child(qr)
			expires = Time.get_ticks_msec() + 120000
			return

func _process(_delta: float) -> void:
	if controller:
		controller.poll()
		if controller.closed:
			status.text = "Disconnected. Restart to invite again."
	elif expires and Time.get_ticks_msec() >= expires:
		lobby.stop()
		status.text = "Expired. Restart to invite again."
		expires = 0
	elif expires:
		controller = lobby.poll()
		if controller:
			lobby.stop()
			controller.received.connect(_receive)

func _receive(message: Dictionary) -> void:
	if message == {"tap": true}:
		taps += 1
		status.text = "Taps: %d" % taps

func _exit_tree() -> void:
	lobby.stop()
	if controller:
		controller.close()
