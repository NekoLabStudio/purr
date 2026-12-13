import { AwsClient } from "aws4fetch";
import type { Env } from "../env";
import { SERVICE_VERSION } from "../version";
import { now } from "../time";
import { bytes, writer, type Inventory, type Recipient } from "./format";

// Restore parents before their children. Sessions, one-time codes, pending challenges and
// the scheduler's lease are intentionally transient.
export const tables = [
	"accounts",
	"identities",
	"device_grants",
	"save_slots",
	"email_limits",
	"reports",
	"blocks",
	"ratings",
	"cheat_kicks",
	"banned_identities",
	"crash_groups",
	"crash_reports",
	"ownership",
	"ownership_proofs",
	"turn_credentials",
	"leaderboards",
	"scores",
	"live_config",
	"feedback",
	"account_activity",
	"stats",
	"stat_days",
	"player_stats",
	"portal_staff",
	"portal_keys",
	"portal_settings",
] as const;

export const secrets = [
	"ADMIN_EMAIL",
	"PORTAL_SECRET",
	"IDENTITY_SECRET",
	"IDENTITY_SECRET_PREVIOUS",
	"SESSION_SECRET",
	"STEAM_WEB_API_KEY",
	"PLAY_GAMES_CLIENTS",
	"SMTP2GO_API_KEY",
	"TURN_KEY_ID",
	"TURN_KEY_API_TOKEN",
	"TURN_SERVERS",
	"TURN_SECRET",
	"PLAY_INTEGRITY_SERVICE_ACCOUNT",
] as const;
const variables = [
	"GAMES",
	"AUTO_BAN",
	"REPORT_RULES",
	"PLAYER_PORTAL",
	"INDEX_PLAYER_PORTAL",
	"MAX_PLAYER_EMAILS_PER_HOUR",
	"MAX_PLAYER_EMAILS_PER_DAY",
	"EMAIL_DRIVER",
	"EMAIL_FROM",
	"MODERATION_EMAIL",
	"FEEDBACK_EMAIL",
	"SMTP2GO_API_URL",
	"INACTIVE_ACCOUNT_DAYS",
	"DEVICE_GRANT_DAYS",
	"GUEST_TOKEN_HOURS",
	"SESSION_DAYS",
	"MAX_SAVE_BYTES",
	"MAX_SAVE_SLOTS",
	"MAX_CRASH_REPORT_BYTES_PER_DAY",
	"MAX_FEEDBACK_BYTES_PER_DAY",
	"TURN_DAILY_CREDENTIALS",
	"IDENTITY_KEY_VERSION",
] as const;
export interface Destination {
	endpoint: string;
	bucket: string;
	prefix: string;
	region: string;
	accessKeyId: string;
	secretAccessKey: string;
	cadence: string;
	hour: number;
	day: number;
	interval: number;
}
export interface Snapshot {
	bindings: Partial<Env>;
	rows: Record<string, Record<string, string | number | null>[]>;
	target: { recipient: string; config: string };
}

export class UploadError extends Error {}

export async function snapshot(env: Env, target: Snapshot["target"], recipient: Recipient, destination: Destination) {
	const { endpoint, bucket, prefix, region, accessKeyId, secretAccessKey } = destination;
	const client = new AwsClient({ accessKeyId, secretAccessKey, region, service: "s3", retries: 2 });
	const id = new Date().toISOString().replace(/[:.]/g, "-") + "-" + crypto.randomUUID();
	const folder = [prefix, id].filter(Boolean).join("/");
	async function put(name: string, body: ArrayBuffer) {
		const response = await client.fetch(endpoint + "/" + bucket + "/" + folder + "/" + name, {
			method: "PUT",
			body,
			redirect: "manual",
			headers: { "content-type": "application/octet-stream" },
		});
		await response.body?.cancel();
		if (!response.ok) throw new UploadError("S3 returned HTTP " + response.status);
	}

	const cipher = await writer(recipient, id);
	const inventory: Inventory = { version: SERVICE_VERSION, created: now(), objects: [] };
	// A single transactional batch keeps references consistent. Never serialise arbitrary
	// environment entries (runtime resources, application bindings or the host's environment).
	const results = await env.DB.batch(tables.map((name) => env.DB.prepare("SELECT * FROM " + name)));
	const rows = Object.fromEntries(tables.map((name, i) => [name, results[i].results]));
	const bindings = Object.fromEntries([...variables, ...secrets].filter((name) => env[name] !== undefined).map((name) => [name, env[name]]));
	await put("1.bin", await cipher.encrypt(1, bytes({ bindings, rows, target })));
	let cursor: string | undefined;
	for (;;) {
		const page = await env.SAVES.list({ prefix: "", cursor });
		for (const entry of page.objects) {
			// Ignore unrelated files and never recursively archive the destination.
			if (!(entry.key.startsWith("accounts/") || entry.key.startsWith("discarded/") || entry.key === "portal/logo")) continue;
			const object = await env.SAVES.get(entry.key);
			if (!object || object.etag !== entry.etag) throw new UploadError("Storage changed during backup. Retry when quieter.");
			inventory.objects.push({ key: entry.key, metadata: object.customMetadata ?? {}, uploaded: object.uploaded.getTime() });
			const index = inventory.objects.length + 1;
			await put(index + ".bin", await cipher.encrypt(index, await object.arrayBuffer()));
		}
		if (!page.truncated) break;
		cursor = page.cursor;
	}
	await put("manifest.json", await cipher.manifest(inventory));
	return folder;
}
