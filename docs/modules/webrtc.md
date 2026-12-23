# WebRTC

Use `WebRTCPeerConnection` and `WebRTCMultiplayerPeer` to send game data between peers. Purr includes [libdatachannel](https://github.com/paullouisageneau/libdatachannel), so you can follow [Godot's WebRTC tutorial](https://docs.godotengine.org/en/latest/tutorials/networking/webrtc.html) without installing an extension. Purr supports data channels only. Audio and video tracks aren't available.

## Try a local connection

From the Purr source directory, run the WebRTC sample.

```sh
purr --headless --path samples/webrtc -s test.gd
```

The sample connects two peers in one process. It sends messages in both directions and checks that reliable messages arrive once and in order as the peers switch ICE servers.

## Configure the connection

Pass `iceServers` to `WebRTCPeerConnection.initialize()`. To route all traffic through TURN, include a TURN server and set `iceTransportPolicy` to `"relay"`.

For finer control, pass a `libdatachannel` dictionary in the same configuration. It accepts `enableIceTcp`, `enableIceUdpMux`, `portRangeBegin`, `portRangeEnd` and `mtu`.

A GDExtension can replace Purr's implementation by calling `WebRTCPeerConnection.set_default_extension()`.

## A browser controller on the same Wi-Fi

Open [the browser controller sample](https://github.com/NekoLabStudio/purr/tree/main/samples/browser_controller) on a trusted private network. Scan its QR code within two minutes and tap the browser button. The sample counts taps from the first connection. Restart to invite again.

The host serves one page over local HTTP and exchanges SDP on the same path. Both peers negotiate data channel 1 and the browser initiates ICE using the selected private IPv4 interface. No internet or relay is required. Allow local network access and TCP and UDP traffic between devices. A VPN, an isolated network or browser restrictions can prevent connection.

The HTTP page and signalling are unauthenticated. Keep the sample on trusted networks. Use host approval and validate every command in a game. Never send credentials or personal data. Closing the lobby leaves established channels under the caller's control.
