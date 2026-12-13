import type { ServerWebSocket } from "bun";
import type { Env } from "../src/env";

// The build resolves cloudflare:workers here. One serial queue per live lobby or matchmaking
// pool keeps storage reads, alarms and socket callbacks ordered, including across awaits.
export class DurableObject {
	constructor(
		protected ctx: Context,
		protected env: Env,
	) {}
}

export class Socket {
	peer?: ServerWebSocket<Socket>;
	queue: string[] = [];
	attachment: unknown;
	context!: Context;
	serializeAttachment(value: unknown) {
		this.attachment = structuredClone(value);
	}
	deserializeAttachment() {
		return structuredClone(this.attachment);
	}
	send(text: string) {
		if (this.peer) this.peer.send(text);
		else this.queue.push(text);
	}
	close(code: number, reason: string) {
		this.peer?.close(code, reason);
	}
	disconnected() {
		const ctx = this.context;
		ctx
			.enqueue(async () => {
				ctx.sockets.delete(this);
				await ctx.handler.webSocketClose?.(this);
			})
			.catch(failed);
	}
}

class Upgrade extends Response {
	constructor(readonly socket: Socket) {
		super(null);
	}
	override get status() {
		return 101;
	}
}

function failed() {
	console.error("Socket operation failed");
}

export function openSocket() {
	const server = new Socket();
	return { server: server as unknown as WebSocket, upgrade: () => new Upgrade(server) };
}

export function upgrade(request: Request, response: Response, server: Bun.Server<Socket>) {
	if (!(response instanceof Upgrade)) return response;
	if (server.upgrade(request, { data: response.socket })) return;
	response.socket.disconnected();
	return new Response("Upgrade failed", { status: 400 });
}

export const websocket: Bun.WebSocketHandler<Socket> = {
	maxPayloadLength: 65536,
	idleTimeout: 0,
	open(peer) {
		peer.data.peer = peer;
		for (const text of peer.data.queue) peer.send(text);
		peer.data.queue = [];
	},
	message(peer, data) {
		const socket = peer.data;
		const ctx = socket.context;
		ctx.enqueue(() => ctx.handler.webSocketMessage(socket, typeof data === "string" ? data : new Uint8Array(data).buffer)).catch(failed);
	},
	close(peer) {
		peer.data.disconnected();
	},
};

interface Handler {
	create?(...args: string[]): Promise<boolean>;
	fetch(request: Request): Promise<Response>;
	webSocketMessage(socket: Socket, data: string | ArrayBuffer): Promise<void>;
	webSocketClose?(socket: Socket): Promise<void>;
	alarm(): Promise<void>;
}

class Context {
	handler!: Handler;
	sockets = new Set<Socket>();
	values = new Map<string, unknown>();
	timer?: ReturnType<typeof setTimeout>;
	pending = 0;
	tail = Promise.resolve();
	constructor(
		private release: () => void,
		private pool: boolean,
	) {}
	enqueue<T>(task: () => Promise<T>) {
		this.pending++;
		const result = this.tail.then(task);
		this.tail = result
			.then(
				() => {},
				() => {},
			)
			.finally(() => {
				if (!--this.pending && !this.sockets.size && (this.pool || !this.values.size)) {
					clearTimeout(this.timer);
					this.release();
				}
			});
		return result;
	}
	waitUntil(task: Promise<unknown>) {
		task.catch(failed);
	}
	acceptWebSocket(socket: Socket) {
		socket.context = this;
		this.sockets.add(socket);
	}
	getWebSockets() {
		return [...this.sockets];
	}
	storage = {
		get: async (key: string) => structuredClone(this.values.get(key)),
		put: async (key: string | Record<string, unknown>, value?: unknown) => {
			for (const [name, item] of Object.entries(typeof key === "string" ? { [key]: value } : key)) this.values.set(name, structuredClone(item));
		},
		deleteAll: async () => this.values.clear(),
		setAlarm: async (time: number) => {
			clearTimeout(this.timer);
			this.timer = setTimeout(() => this.enqueue(() => this.handler.alarm()).catch(failed), time - Date.now());
		},
	};
}

export function namespace(env: Env, Class: new (ctx: DurableObjectState, env: Env) => unknown, pool = false) {
	const rooms = new Map<string, Context>();
	return {
		getByName(name: string) {
			let room = rooms.get(name);
			if (!room) {
				room = new Context(() => rooms.delete(name), pool);
				room.handler = new Class(room as unknown as DurableObjectState, env) as Handler;
				rooms.set(name, room);
			}
			const ctx = room;
			return {
				create: (...args: string[]) => ctx.enqueue(() => ctx.handler.create!(...args)),
				fetch: (request: Request) => ctx.enqueue(() => ctx.handler.fetch(request)),
			};
		},
	};
}
