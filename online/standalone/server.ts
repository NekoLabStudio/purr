import { restore } from "./restore";
import { existsSync, mkdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import worker, { Lobby, Matchmaker } from "../src/index";
import type { Env } from "../src/env";
import { randomToken } from "../src/crypto";
import { normaliseEmail } from "../src/email_codes";
import { useTemplates } from "../src/email_templates";
import { storage } from "./storage";
import { namespace, openSocket, upgrade, websocket, type Socket } from "./objects";

declare const EMBEDDED: {
	migrations: Record<string, string>;
	templates: Record<string, string>;
	vars: Partial<Env>;
	ratelimits: { name: string; simple: { limit: number; period: number } }[];
};

// SQLite, its journal and all newly created service files are private to this user.
process.umask(0o077);
if (process.argv[2] === "restore") {
	try {
		await restore(process.argv.slice(3), EMBEDDED.migrations);
	} catch (error) {
		console.error("Could not restore the backup. Check the key, snapshot and destination.", error instanceof Error ? error.name : "");
		console.error("Usage: purr-online restore SNAPSHOT_DIRECTORY RECOVERY_FILE NEW_DIRECTORY");
		process.exit(1);
	}
	process.exit(0);
}

const dir = process.env.PURR_DATA || "purr-data";
mkdirSync(dir, { recursive: true, mode: 0o700 });
const file = join(dir, "instance.json");
if (!existsSync(file)) {
	const admin = normaliseEmail(process.env.ADMIN_EMAIL || prompt("First administrator email"));
	writeFileSync(
		file,
		JSON.stringify(
			{
				ADMIN_EMAIL: admin,
				IDENTITY_SECRET: randomToken(),
				SESSION_SECRET: randomToken(),
				PORTAL_SECRET: randomToken(),
				EMAIL_DRIVER: "log",
				GAMES: {},
			},
			null,
			2,
		),
		{ flag: "wx", mode: 0o600 },
	);
}
const settings = await Bun.file(file).json();
const { DB, SAVES, expire } = storage(join(dir, "online.sqlite"), EMBEDDED.migrations);
useTemplates(EMBEDDED.templates);
const env: Env = { ...EMBEDDED.vars, ...settings, DB, SAVES, openSocket };
for (const key of [
	"ADMIN_EMAIL",
	"EMAIL_DRIVER",
	"EMAIL_FROM",
	"SMTP2GO_API_KEY",
	"STEAM_WEB_API_KEY",
	"PLAY_GAMES_CLIENTS",
	"PLAY_INTEGRITY_SERVICE_ACCOUNT",
	"TURN_SERVERS",
	"TURN_SECRET",
	"TURN_KEY_ID",
	"TURN_KEY_API_TOKEN",
] as const) {
	if (process.env[key]) env[key] = process.env[key];
}
env.LOBBIES = namespace(env, Lobby) as unknown as Env["LOBBIES"];
env.MATCHMAKERS = namespace(env, Matchmaker, true) as unknown as Env["MATCHMAKERS"];
for (const { name, simple } of EMBEDDED.ratelimits) {
	const hits = new Map<string, number>();
	setInterval(() => hits.clear(), simple.period * 1000);
	Object.assign(env, {
		[name]: {
			async limit({ key }: { key: string }) {
				const count = (hits.get(key) ?? 0) + 1;
				hits.set(key, count);
				return { success: count <= simple.limit };
			},
		},
	});
}

function schedule(backup: boolean) {
	const next = new Date();
	if (backup) {
		next.setUTCMinutes(7, 0, 0);
		if (+next <= Date.now()) next.setUTCHours(next.getUTCHours() + 1);
	} else {
		next.setUTCHours(4, 17, 0, 0);
		if (+next <= Date.now()) next.setUTCDate(next.getUTCDate() + 1);
	}
	setTimeout(async () => {
		try {
			if (!backup) expire();
			await worker.scheduled({ cron: backup ? "7 * * * *" : "17 4 * * *", scheduledTime: +next } as ScheduledController, env);
		} catch {
			console.error(backup ? "Scheduled backup failed" : "Daily maintenance failed");
		}
		schedule(backup);
	}, +next - Date.now());
}
schedule(false);
schedule(true);
const hostname = process.env.PURR_HOST || "127.0.0.1";
if (env.EMAIL_DRIVER === "log" && hostname !== "127.0.0.1") throw new Error("Configure SMTP2GO before listening outside loopback.");
const publicOrigin = process.env.PURR_ORIGIN ? new URL(process.env.PURR_ORIGIN) : undefined;
if (publicOrigin && (publicOrigin.protocol !== "https:" || env.EMAIL_DRIVER === "log"))
	throw new Error("Use an HTTPS origin and configure SMTP2GO before exposing the service.");
const server = Bun.serve<Socket>({
	hostname,
	port: Number(process.env.PORT || 8787),
	websocket,
	async fetch(request, server) {
		const ip = server.requestIP(request)?.address ?? "unknown";
		request.headers.set("cf-connecting-ip", process.env.PURR_TRUST_PROXY === "1" ? request.headers.get("x-real-ip") || ip : ip);
		let incoming = request;
		if (publicOrigin) {
			const url = new URL(request.url);
			url.protocol = publicOrigin.protocol;
			url.host = publicOrigin.host;
			url.port = publicOrigin.port;
			incoming = new Request(url.href, { method: request.method, headers: request.headers, body: request.body });
		}
		return upgrade(request, await worker.fetch(incoming, env, { waitUntil: (task) => void task }), server);
	},
});
console.log("Purr online", publicOrigin?.origin ?? server.url.href.replace("127.0.0.1", "localhost"));
