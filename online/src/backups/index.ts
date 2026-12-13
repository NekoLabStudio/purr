import type { Env } from "../env";
import { HttpError } from "../http";
import { now } from "../time";
import { seal, unseal } from "../portal/secrets";
import { check } from "../portal/validation";
import { card, date, e, form, hidden, input, select } from "../portal/view";
import { generateRecovery, type Recipient } from "./format";
import { snapshot, UploadError, type Destination } from "./snapshot";

interface Target {
	recipient: string;
	config: string | null;
	slot: number | null;
	lease: string | null;
	started: number | null;
	success: number | null;
	snapshot: string | null;
	error: string | null;
}
const cadences = ["manual", "every_6_hours", "every_12_hours", "daily", "weekly", "monthly", "custom"];
const weekdays = ["Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"];
const hourSeconds = 3600;
const leaseSeconds = hourSeconds;

// The last scheduled instant in UTC. A missed tick is caught up on the next invocation.
export function latestSlot(d: Destination, time: number) {
	if (d.cadence === "manual") return null;
	const utc = new Date(time * 1000);
	if (d.cadence === "monthly") {
		const month = utc.getUTCMonth(),
			year = utc.getUTCFullYear();
		const first = Date.UTC(year, month, 1, d.hour) / 1000;
		return time >= first ? first : Date.UTC(year, month - 1, 1, d.hour) / 1000;
	}
	const span = ({ every_6_hours: 6, every_12_hours: 12, daily: 24, weekly: 168, custom: d.interval } as Record<string, number>)[d.cadence] * hourSeconds;
	// Unix day zero is Thursday.
	const anchor = (d.hour + (d.cadence === "weekly" ? (d.day - 4) * 24 : 0)) * hourSeconds;
	return Math.floor((time - anchor) / span) * span + anchor;
}

async function getTarget(env: Env) {
	return env.DB.prepare("SELECT * FROM backup_target WHERE id=1").first<Target>();
}

export async function runBackup(env: Env, manual = false) {
	const target = await getTarget(env);
	if (!target?.config) {
		if (manual) throw new HttpError(400, "not_configured", "Save a destination first.");
		return;
	}
	const d = await unseal<Destination>(env, "s3", target.config);
	const time = now(),
		slot = latestSlot(d, time);
	if (!manual && (slot === null || (target.slot !== null && target.slot >= slot))) return;
	const lease = crypto.randomUUID();
	const claimed = await env.DB.prepare(
		`UPDATE backup_target SET lease=?1,started=?2,error=NULL
		WHERE id=1 AND config=?3 AND recipient=?4 AND (lease IS NULL OR started<=?5)
		AND (?6=1 OR slot IS NULL OR slot<?7)`,
	)
		.bind(lease, time, target.config, target.recipient, time - leaseSeconds, Number(manual), slot)
		.run();
	if (!claimed.meta.changes) {
		if (manual) throw new HttpError(409, "busy", "A backup is already running or the destination changed.");
		return;
	}
	try {
		const recipient = await unseal<Recipient>(env, "recipient", target.recipient);
		const path = await snapshot(env, { recipient: target.recipient, config: target.config }, recipient, d);
		await env.DB.prepare("UPDATE backup_target SET slot=?,lease=NULL,success=?,snapshot=?,error=NULL WHERE lease=?").bind(slot, now(), path, lease).run();
	} catch (error) {
		// Never return a provider response, exception text, request signature or credential.
		const message = error instanceof UploadError ? error.message : "Backup failed. Check the destination, credentials and runtime limits.";
		await env.DB.prepare("UPDATE backup_target SET lease=NULL,error=? WHERE lease=?").bind(message, lease).run();
		throw new HttpError(502, "backup_failed", message);
	}
}

type Fields = Record<string, string>;
function destination(f: Fields, previous: Destination | null, local: boolean): Destination {
	let url: URL;
	try {
		url = new URL(f.endpoint);
	} catch {
		throw new HttpError(400, "invalid", "Enter the S3 API endpoint.");
	}
	check(
		(url.protocol === "https:" || (local && url.protocol === "http:" && ["localhost", "127.0.0.1"].includes(url.hostname))) &&
			!url.username &&
			!url.password &&
			!url.search &&
			!url.hash &&
			url.pathname === "/",
		"Use an HTTPS S3 origin without the bucket or path.",
	);
	const endpoint = url.origin,
		bucket = f.bucket,
		region = f.region,
		prefix = (f.prefix ?? "").replace(/^\/+|\/+$/g, "");
	check(
		/^[a-z0-9][a-z0-9.-]{1,61}[a-z0-9]$/.test(bucket) &&
			/^[a-z0-9-]{1,64}$/.test(region) &&
			/^[a-zA-Z0-9_/-]{0,128}$/.test(prefix) &&
			!prefix.includes("//"),
		"Check the bucket, region and prefix.",
	);
	check(!/^(accounts|discarded|portal)(\/|$)/.test(prefix), "Choose a prefix outside the service’s own storage paths.");
	const unchanged = previous && previous.endpoint === endpoint && previous.bucket === bucket && previous.region === region;
	const accessKeyId = f.accessKeyId?.trim() || (unchanged && previous.accessKeyId);
	const secretAccessKey = f.secretAccessKey?.trim() || (unchanged && previous.secretAccessKey);
	check(accessKeyId && secretAccessKey && accessKeyId.length <= 256 && secretAccessKey.length <= 512, "Enter both credentials for a new destination.");
	const cadence = f.cadence,
		hour = Number(f.hour),
		day = weekdays.indexOf(f.day),
		interval = Number(f.interval);
	check(
		cadences.includes(cadence) &&
			Number.isInteger(hour) &&
			hour >= 0 &&
			hour < 24 &&
			day >= 0 &&
			Number.isInteger(interval) &&
			interval >= 1 &&
			interval <= 8760,
	);
	return { endpoint, bucket, region, prefix, accessKeyId, secretAccessKey, cadence, hour, day, interval };
}

export async function backups(env: Env, owner: boolean, f?: Fields): Promise<string | Response> {
	const target = await getTarget(env);
	const busy = Boolean(target?.lease && target.started && target.started > now() - leaseSeconds);
	if (f?.action === "key") {
		if (!owner) throw new HttpError(403, "forbidden", "Only the instance owner can change the recovery key.");
		check(!target || f.confirm === "ROTATE", "Type ROTATE to replace the recovery key.");
		check(!busy, "A backup is running.");
		const { recipient, recovery } = await generateRecovery();
		const encrypted = await seal(env, "recipient", recipient);
		const saved = target
			? await env.DB.prepare(
					"UPDATE backup_target SET recipient=?,config=NULL,slot=NULL,lease=NULL WHERE id=1 AND recipient=? AND (lease IS NULL OR started<=?)",
				)
					.bind(encrypted, target.recipient, now() - leaseSeconds)
					.run()
			: await env.DB.prepare("INSERT OR IGNORE INTO backup_target(id,recipient) VALUES (1,?)").bind(encrypted).run();
		check(saved.meta.changes, "The target changed. Refresh this page.");
		return new Response(JSON.stringify(recovery), {
			headers: {
				"content-type": "application/octet-stream",
				"content-disposition": `attachment; filename="purr-recovery-${recipient.fingerprint}.json"`,
				"cache-control": "no-store",
				"x-content-type-options": "nosniff",
			},
		});
	}
	const intro =
		"<p>Snapshots include player data, saves, staff accounts and all service secrets. Store the recovery file offline. It is available once and cannot be recovered here.</p>";
	if (!target) {
		check(!f, "Create a recovery key first.");
		return card(
			"Recovery key",
			intro +
				(owner
					? form("backups", hidden("action", "key"), "Generate and download recovery key") +
						'<p><a href="/portal/backups">Continue after saving the file →</a></p>'
					: "Ask the instance owner to create the recovery key."),
		);
	}
	if (f?.action === "run") {
		await runBackup(env, true);
		return "";
	}
	const rotate = owner
		? "<details><summary>Replace recovery key</summary>" +
			intro +
			form(
				"backups",
				hidden("action", "key") +
					input("confirm", "", "text", "Type ROTATE to clear the destination and replace the key. Keep old keys for earlier backups.", "required"),
				"Replace and download",
				true,
			) +
			"</details>"
		: "";
	let recipient: Recipient, d: Destination | null;
	try {
		recipient = await unseal<Recipient>(env, "recipient", target.recipient);
		d = target.config ? await unseal<Destination>(env, "s3", target.config) : null;
	} catch {
		check(!f, "Restore the portal secret first.");
		return card("Backups paused", "Restore the original portal secret or ask the owner to generate a new key and reconfigure backups.") + rotate;
	}
	if (f) {
		check(f.action === "save" && f.fingerprint === recipient.fingerprint, "Refresh the page and confirm the recovery key.");
		const config = destination(f, d, !!env.openSocket && env.EMAIL_DRIVER === "log");
		const saved = await env.DB.prepare(
			"UPDATE backup_target SET config=?,slot=NULL,lease=NULL,error=NULL WHERE id=1 AND recipient=? AND (lease IS NULL OR started<=?)",
		)
			.bind(await seal(env, "s3", config), target.recipient, now() - leaseSeconds)
			.run();
		check(saved.meta.changes, "A backup is running or the key changed.");
		return "";
	}
	const status = busy ? "Running" : target.error || (target.lease ? "Previous backup interrupted" : d ? "Ready" : "Choose a destination");
	return (
		card(
			"Encrypted snapshots",
			`<p>${e(status)} · Recovery key ${e(recipient.fingerprint)}</p>` +
				(target.success ? `<p>Last successful backup · ${date(target.success)}</p><pre>${e(target.snapshot)}</pre>` : "<p>No successful backup yet.</p>") +
				(d && !busy ? form("backups", hidden("action", "run"), "Back up now") : ""),
		) +
		card(
			"S3-compatible storage",
			form(
				"backups",
				hidden("action", "save") +
					hidden("fingerprint", recipient.fingerprint) +
					input("endpoint", d?.endpoint, "url", "S3 endpoint, without the bucket", "required") +
					'<div class="grid">' +
					input("region", d?.region ?? "auto", "text", "Region", "required") +
					input("bucket", d?.bucket, "text", "Bucket", "required") +
					input("prefix", d?.prefix ?? "purr") +
					"</div>" +
					(d ? "<p>Leave credentials blank to keep them for this destination.</p>" : "") +
					input("accessKeyId", "", "password", "Access key ID", "autocomplete=new-password") +
					input("secretAccessKey", "", "password", "Secret access key", "autocomplete=new-password") +
					"<h2>Schedule</h2>" +
					select("cadence", cadences, d?.cadence ?? "daily", "Frequency") +
					'<div class="grid">' +
					input("hour", d?.hour ?? 3, "number", "Start hour (UTC)", "required min=0 max=23") +
					select("day", weekdays, weekdays[d?.day ?? 0], "Day for weekly backups") +
					input("interval", d?.interval ?? 24, "number", "Custom interval (hours)", "required min=1 max=8760") +
					"</div>" +
					"<p>Checked hourly at 7 minutes past. The first check runs a backup even if it has to catch up. Monthly runs on the first. Set the bucket’s lifecycle policy to expire old backups.</p>" +
					'<label><input type="checkbox" required> The recovery file is stored safely</label>',
				"Save backup settings",
			),
		) +
		rotate
	);
}
