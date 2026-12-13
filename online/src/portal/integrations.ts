// Deployment credentials remain in the host's secret store. Web overrides are write-only
// and encrypted separately from the database, using a domain-specific key.
import type { Env } from "../env";
import { seal, unseal } from "./secrets";
import { parseSender } from "../email";
import { normaliseEmail } from "../email_codes";
import { check, parse } from "./validation";
import { card, form, input, hidden, select } from "./view";

const credentials = {
	STEAM_WEB_API_KEY: "Steam Web API key",
	PLAY_GAMES_CLIENTS: "Play Games OAuth clients by game (JSON)",
	PLAY_INTEGRITY_SERVICE_ACCOUNT: "Play Integrity service account (JSON)",
	SMTP2GO_API_KEY: "SMTP2GO API key",
	TURN_KEY_ID: "Cloudflare TURN key ID",
	TURN_KEY_API_TOKEN: "Cloudflare TURN API token",
	TURN_SERVERS: "Self-hosted ICE servers (JSON array)",
	TURN_SECRET: "coturn shared secret",
};
type Overrides = Partial<Record<keyof typeof credentials | "EMAIL_FROM" | "EMAIL_DRIVER", string>>;

export function decrypt(env: Env, value: string) {
	return unseal<Overrides>(env, "integrations", value);
}

export async function integrations(env: Env, fields?: Record<string, string>) {
	const id = "integrations";
	const saved = await env.DB.prepare("SELECT value FROM portal_settings WHERE name=?").bind(id).first<string>("value");
	let overrides: Overrides = {};
	let readable = true;
	if (saved) {
		try {
			overrides = await decrypt(env, saved);
		} catch {
			readable = false;
		}
	}
	if (fields?.reset) {
		await env.DB.prepare("DELETE FROM portal_settings WHERE name=?").bind(id).run();
		return "";
	}
	if (fields) {
		check(readable, "Restore deployment settings first.");
		for (const name of Object.keys(credentials) as (keyof typeof credentials)[]) {
			const value = fields[name]?.trim();
			if (fields["clear_" + name]) overrides[name] = "";
			else if (value) {
				if (name === "TURN_SERVERS") {
					const servers = parse(value);
					check(Array.isArray(servers) && servers.every((s) => s?.urls && (typeof s.urls === "string" || Array.isArray(s.urls))));
				}
				if (name === "PLAY_GAMES_CLIENTS") {
					const clients = parse(value);
					check(
						clients && typeof clients === "object" && !Array.isArray(clients) && Object.values(clients).every((c: any) => c?.client_id && c.client_secret),
					);
				}
				if (name === "PLAY_INTEGRITY_SERVICE_ACCOUNT") {
					const key = parse(value);
					check(key?.client_email && key.private_key);
				}
				overrides[name] = value;
			}
		}
		if (fields.EMAIL_DRIVER) {
			check(fields.EMAIL_DRIVER === "smtp2go" || (fields.EMAIL_DRIVER === "cloudflare" && env.EMAIL));
			overrides.EMAIL_DRIVER = fields.EMAIL_DRIVER;
		}
		if (fields.EMAIL_FROM) {
			check(!/[\r\n]/.test(fields.EMAIL_FROM));
			normaliseEmail(parseSender(fields.EMAIL_FROM).email);
			overrides.EMAIL_FROM = fields.EMAIL_FROM;
		}
		const effective = { ...env, ...overrides };
		check(effective.EMAIL_DRIVER !== "smtp2go" || effective.SMTP2GO_API_KEY, "Set the SMTP2GO key first.");
		check(Boolean(effective.TURN_KEY_ID) === Boolean(effective.TURN_KEY_API_TOKEN), "Cloudflare TURN requires both credentials.");
		await env.DB.prepare("INSERT OR REPLACE INTO portal_settings VALUES (?,?)")
			.bind(id, await seal(env, "integrations", overrides))
			.run();
		return "";
	}
	const inputs = (Object.keys(credentials) as (keyof typeof credentials)[])
		.map(
			(k) =>
				`<div>${input(k, "", "password", credentials[k] + (env[k] ? " · set" : " · unset"), "autocomplete=new-password")}<label><input type="checkbox" name="clear_${k}"> Disable</label></div>`,
		)
		.join("");
	const drivers = env.EMAIL ? ["cloudflare", "smtp2go"] : ["smtp2go"];
	if (env.EMAIL_DRIVER === "log") drivers.unshift("");
	return (
		card(
			"Email, platform sign-ins and relays",
			readable
				? form(
						id,
						"<p>Leave a credential blank to keep its current value. Cloudflare TURN takes priority over self-hosted servers.</p>" +
							select("EMAIL_DRIVER", drivers, env.EMAIL_DRIVER, "Email provider") +
							input("EMAIL_FROM", env.EMAIL_FROM, "text", "Sender") +
							'<div class="grid">' +
							inputs +
							"</div>",
						"Save integrations",
					)
				: "The portal secret changed. Restore deployment settings and enter your credentials again.",
		) +
		card(
			"Deployment settings",
			form(
				id,
				hidden("reset", "1") + '<label><input type="checkbox" required> Remove all web overrides for integrations</label>',
				"Restore deployment settings",
				true,
			),
		)
	);
}
