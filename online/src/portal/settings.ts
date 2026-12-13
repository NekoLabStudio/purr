import type { Env, GameSettings } from "../env";
import { check, parse } from "./validation";
import { normaliseEmail } from "../email_codes";
import { decrypt } from "./integrations";
import { checkName } from "../saves";

export const gameFields = {
	name: "text",
	steam_app_id: "number",
	extra_steam_app_ids: "numbers",
	bundle_ids: "strings",
	play_games: "boolean",
	play_package: "text",
	check_ownership: "boolean",
	other_stores: "boolean",
	test_builds: "boolean",
	device_accounts: "boolean",
	min_version: "text",
	max_version: "text",
	lobbies: "boolean",
	ranked_agreement: "agreement",
	report_failed_checks: "boolean",
	kick_cheaters: "boolean",
	turn_needs_platform: "boolean",
	crash_reports: "boolean",
	max_save_bytes: "number",
	max_save_slots: "number",
} satisfies Record<keyof GameSettings, string>;

export const limits = [
	"MAX_PLAYER_EMAILS_PER_HOUR",
	"MAX_PLAYER_EMAILS_PER_DAY",
	"SESSION_DAYS",
	"DEVICE_GRANT_DAYS",
	"GUEST_TOKEN_HOURS",
	"INACTIVE_ACCOUNT_DAYS",
	"MAX_SAVE_BYTES",
	"MAX_SAVE_SLOTS",
	"MAX_CRASH_REPORT_BYTES_PER_DAY",
	"MAX_FEEDBACK_BYTES_PER_DAY",
	"TURN_DAILY_CREDENTIALS",
] as const;
export const recipients = ["MODERATION_EMAIL", "FEEDBACK_EMAIL"] as const;
export const rules = ["AUTO_BAN", "REPORT_RULES"] as const;

export function positive(value: unknown) {
	const n = Number(value);
	check(Number.isSafeInteger(n) && n > 0 && n <= 2147483647, "Enter a positive whole number.");
	return n;
}

export function gameSettings(fields: Record<string, string>) {
	const data: Record<string, unknown> = {};
	for (const [name, type] of Object.entries(gameFields)) {
		const value = fields[name]?.trim();
		if (!value) continue;
		check(value.length <= 512);
		switch (type) {
			case "boolean":
				check(["true", "false"].includes(value));
				data[name] = value === "true";
				break;
			case "number":
				data[name] = positive(value);
				break;
			case "agreement":
				check(["all", "host", "majority"].includes(value));
				data[name] = value;
				break;
			case "numbers":
				data[name] = value.split(",").map(positive);
				break;
			case "strings":
				data[name] = value
					.split(",")
					.map((s) => s.trim())
					.filter(Boolean);
				break;
			default:
				data[name] = value;
		}
	}
	return data;
}

function validateRule(rule: any, auto: boolean, ban: boolean) {
	check(rule && typeof rule === "object");
	for (const key of [auto ? "kicks" : "reporters", "within_days"]) check(positive(rule[key]) === rule[key]);
	if (ban) check(Array.isArray(rule.ban_days) && rule.ban_days.length && rule.ban_days.every((n: unknown) => n === null || positive(n) === n));
	if (!auto) {
		check(Array.isArray(rule.reasons) && rule.reasons.length && rule.reasons.every((r: string) => ["abuse", "name", "cheating", "other"].includes(r)));
		if (rule.min_reporter_age_days !== undefined) check(Number.isInteger(rule.min_reporter_age_days) && rule.min_reporter_age_days >= 0);
	}
}

export async function configure(env: Env, fields: Record<string, string>) {
	const set = (name: string, value: unknown) => env.DB.prepare("INSERT OR REPLACE INTO portal_settings VALUES (?,?)").bind(name, JSON.stringify(value));
	if (fields.game) {
		const game = checkName("game", fields.game);
		check(game !== "__proto__");
		await set("game/" + game, fields.remove ? null : gameSettings(fields)).run();
		return;
	}
	const values: Record<string, unknown> = { PLAYER_PORTAL: fields.PLAYER_PORTAL !== "disabled", INDEX_PLAYER_PORTAL: fields.INDEX_PLAYER_PORTAL === "1" };
	for (const name of limits) if (fields[name]) values[name] = positive(fields[name]);
	for (const name of recipients) values[name] = fields[name] ? normaliseEmail(fields[name]) : "";
	for (const name of rules) {
		const rule = fields[name] ? parse(fields[name]) : null;
		if (rule !== null) {
			if (name === "AUTO_BAN") validateRule(rule, true, true);
			else {
				check(rule && typeof rule === "object" && !Array.isArray(rule));
				for (const [key, item] of Object.entries(rule)) {
					check(key === "ban" || key === "rename");
					validateRule(item, false, key === "ban");
				}
			}
		}
		values[name] = rule;
	}
	const save = set("service", values);
	if (values.PLAYER_PORTAL) await save.run();
	else await env.DB.batch([save, env.DB.prepare("DELETE FROM portal_sessions WHERE account_id IS NOT NULL")]);
}

// Apply changes to a request-local copy. Never mutate a reused Worker binding.
export async function configured(env: Env): Promise<Env> {
	const settings = await env.DB.prepare("SELECT name,value FROM portal_settings WHERE name IN ('service','integrations') OR name LIKE 'game/%'").all<{
		name: string;
		value: string;
	}>();
	if (!settings.results.length) return env;
	const copy = { ...env, GAMES: { ...env.GAMES } };
	for (const { name, value } of settings.results) {
		if (name === "integrations") {
			// Rotating the portal key invalidates web credentials. Deployment bindings still work.
			try {
				Object.assign(copy, await decrypt(env, value));
			} catch {
				console.error("Cannot decrypt portal integrations");
			}
			continue;
		}
		const data = JSON.parse(value);
		if (name === "service") Object.assign(copy, data);
		else if (data === null) delete copy.GAMES[name.slice(5)];
		else copy.GAMES[name.slice(5)] = data;
	}
	return copy;
}
