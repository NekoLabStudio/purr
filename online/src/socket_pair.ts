// A native Worker upgrade or the standalone server's pending Bun upgrade.
export function socketPair(env: { openSocket?: () => { server: WebSocket; upgrade: () => Response } }) {
	if (env.openSocket) return env.openSocket();
	const [client, server] = Object.values(new WebSocketPair());
	return { server, upgrade: () => new Response(null, { status: 101, webSocket: client }) };
}
