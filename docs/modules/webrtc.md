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
