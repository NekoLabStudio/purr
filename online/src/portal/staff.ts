import "reflect-metadata";
import { base64url, fromBase64url, randomToken } from "../crypto";
import { connectionKey, staffHash, verifyEmailCode } from "../email_codes";
import type { Env } from "../env";
import { HttpError, json } from "../http";
import { now } from "../time";
import { check, parse } from "./validation";
import { card, date, e, form, hidden, input, select } from "./view";

export const roles = {
	administrator: ["games", "settings", "integrations", "backups", "branding", "team", "moderation", "leaderboards", "crashes", "feedback", "live_config"],
	moderator: ["moderation", "leaderboards"],
	support: ["feedback"],
	developer: ["crashes", "feedback"],
	operator: ["live_config"],
};
export interface Staff {
	id: string;
	label: string;
	role: keyof typeof roles | "owner";
}

export async function team(env: Env, self: Staff, fields?: Record<string, string>) {
	const db = env.DB;
	if (fields) {
		if (fields.id) {
			check(fields.id !== self.id);
			const target = await db.prepare("SELECT role FROM portal_staff WHERE id=?").bind(fields.id).first<Staff>();
			check(target && target.role !== "owner", "The initial administrator is managed at deployment.");
			if (fields.revoke) await db.prepare("DELETE FROM portal_staff WHERE id=?").bind(fields.id).run();
			else {
				check(Object.hasOwn(roles, fields.role));
				await db.batch([
					db.prepare("UPDATE portal_staff SET role=? WHERE id=?").bind(fields.role, fields.id),
					db.prepare("DELETE FROM portal_sessions WHERE staff=?").bind(fields.id),
					db.prepare("DELETE FROM portal_challenges WHERE staff=?").bind(fields.id),
				]);
			}
		} else {
			check(Object.hasOwn(roles, fields.role) && fields.label?.trim() && fields.label.length <= 60);
			const hash = await staffHash(env, fields.email);
			check(!env.ADMIN_EMAIL || hash !== (await staffHash(env, env.ADMIN_EMAIL)));
			const added = await db.prepare("INSERT OR IGNORE INTO portal_staff VALUES (?,?,?,?)").bind(crypto.randomUUID(), hash, fields.label, fields.role).run();
			check(added.meta.changes, "That address already has access.");
		}
		return "";
	}
	const people = await db
		.prepare("SELECT id,label,role,EXISTS(SELECT 1 FROM portal_keys WHERE staff=portal_staff.id) AS active FROM portal_staff ORDER BY label")
		.all<Staff & { active: number }>();
	const choices = Object.keys(roles);
	return (
		card(
			"Invite a colleague",
			"<p>Ask them to open Staff sign-in and register a passkey with this email. Use a recognisable name so you can manage their access later.</p>" +
				form(
					"team",
					input("label", "", "text", "Staff name", "required") + input("email", "", "email", "Email", "required") + select("role", choices, "support"),
					"Grant access",
				) +
				choices.map((role) => `<p><b>${e(role)}</b> · ${roles[role as keyof typeof roles].join(", ").replaceAll("_", " ")}</p>`).join(""),
		) +
		people.results
			.map((p) =>
				card(
					p.label,
					`<p>${e(p.role)} · ${p.active ? "Registered" : "Awaiting enrolment"}</p>` +
						(p.role === "owner" || p.id === self.id
							? ""
							: form("team", hidden("id", p.id) + select("role", choices, p.role), "Change role") +
								form("team", hidden("id", p.id) + hidden("revoke", "1"), "Revoke access", true)),
				),
			)
			.join("")
	);
}

export function keyButton(kind: "login" | "register" | "backup", title: string, ticket = "") {
	return `<button data-key="${kind}" data-ticket="${e(ticket)}">${e(title)}</button><p role="status"></p>`;
}
export async function keys(env: Env, self: Staff, fields?: Record<string, string>) {
	if (fields) {
		const [result] = await env.DB.batch([
			env.DB.prepare("DELETE FROM portal_keys WHERE id=?1 AND staff=?2 AND (SELECT count(*) FROM portal_keys WHERE staff=?2)>1").bind(fields.id, self.id),
			env.DB.prepare("DELETE FROM portal_sessions WHERE staff=? AND changes()>0").bind(self.id),
			env.DB.prepare("DELETE FROM portal_challenges WHERE staff=? AND changes()>0").bind(self.id),
		]);
		check(result.meta.changes, "Keep at least one passkey.");
		return "";
	}
	const list = await env.DB.prepare("SELECT id,created_at FROM portal_keys WHERE staff=?").bind(self.id).all<{ id: string; created_at: number }>();
	return card(
		self.label,
		`<p>${e(self.role)}</p>` +
			"<p>Confirm changes with an existing passkey. Removing a passkey signs you out on all devices.</p>" +
			keyButton("backup", "Add a backup passkey") +
			list.results
				.map(
					(k) =>
						`<p>${e(k.id.slice(0, 10))}… · ${date(k.created_at)}</p>` +
						(list.results.length > 1 ? form("passkeys", hidden("id", k.id), "Remove passkey", true) : ""),
				)
				.join(""),
	);
}

export async function enrol(env: Env, request: Request, fields: Record<string, string>) {
	const email = await verifyEmailCode(env, request, fields.email, fields.challenge, fields.code, "enrol");
	const hash = await staffHash(env, email);
	if (env.ADMIN_EMAIL && hash === (await staffHash(env, env.ADMIN_EMAIL))) {
		await env.DB.prepare("INSERT OR IGNORE INTO portal_staff VALUES (?,?,'Instance owner','owner')").bind(crypto.randomUUID(), hash).run();
	}
	const person = await env.DB.prepare("SELECT id FROM portal_staff WHERE email_hash=? AND NOT EXISTS (SELECT 1 FROM portal_keys WHERE staff=portal_staff.id)")
		.bind(hash)
		.first<Staff>();
	check(person, "No pending invitation. If you already registered, sign in with your passkey.");
	const ticket = randomToken();
	await env.DB.prepare("INSERT INTO portal_challenges VALUES (?,'',?,'invite',?,?)")
		.bind(ticket, person.id, new URL(request.url).origin, now() + 300)
		.run();
	return keyButton("register", "Create your staff passkey", ticket);
}

interface Challenge {
	staff: string | null;
	challenge: string;
}
// An existing passkey must authorise changes to staff credentials, team access,
// integrations and recovery keys. Approvals are single-use and session-specific.
export async function requireApproval(env: Env, self: Staff, session: string, section: string, approval: string) {
	const used =
		approval &&
		(await env.DB.prepare("DELETE FROM portal_challenges WHERE id=? AND staff=? AND challenge=? AND kind=? AND expires>?")
			.bind(approval, self.id, session, "approved-" + section, now())
			.run());
	if (!used || !used.meta.changes) throw new HttpError(403, "forbidden", "Confirm this change with your passkey.");
}

export async function passkey(
	env: Env,
	request: Request,
	fields: Record<string, string>,
	name: string,
	self: Staff | null,
	session: string,
	login: (id: string) => Promise<Response>,
) {
	// Load WebAuthn only here. It brings a separate ASN.1 implementation used for attestation.
	const { generateAuthenticationOptions, generateRegistrationOptions, verifyAuthenticationResponse, verifyRegistrationResponse } =
		await import("@simplewebauthn/server");
	const { origin, hostname } = new URL(request.url);
	const db = env.DB;
	const { kind, ticket } = fields;
	const confirm = ["confirm-team", "confirm-integrations", "confirm-backups", "confirm-passkeys", "confirm-add"].includes(kind);
	check(["register", "login", "backup"].includes(kind) || (confirm && self));
	const consume = (id: string, type: string) =>
		db
			.prepare("DELETE FROM portal_challenges WHERE id=? AND kind=? AND origin=? AND expires>? RETURNING staff,challenge")
			.bind(id, type, origin, now())
			.first<Challenge>();
	if (!fields.response) {
		const { success } = await env.AUTH_LIMITER.limit({ key: connectionKey(request) });
		check(success, "Too many attempts. Try again in a minute.");
		let staff = null;
		if (kind === "register") staff = (await consume(ticket, "invite"))?.staff;
		if (kind === "backup") {
			check(self);
			await requireApproval(env, self, session, "add", fields.approval);
			staff = self.id;
		}
		if (confirm) staff = self!.id;
		check(kind === "login" || staff, "Registration expired.");
		const options =
			staff && !confirm
				? await generateRegistrationOptions({
						rpName: name,
						rpID: hostname,
						userName: (await db.prepare("SELECT label FROM portal_staff WHERE id=?").bind(staff).first<string>("label"))!,
						userID: new Uint8Array(new TextEncoder().encode(staff)),
						authenticatorSelection: { residentKey: "required", userVerification: "required" },
						excludeCredentials: (await db.prepare("SELECT id FROM portal_keys WHERE staff=?").bind(staff).all<{ id: string }>()).results,
					})
				: await generateAuthenticationOptions({ rpID: hostname, userVerification: "required" });
		const id = randomToken();
		await db
			.prepare("INSERT INTO portal_challenges VALUES (?,?,?,?,?,?)")
			.bind(id, options.challenge, staff, kind, origin, now() + 300)
			.run();
		return json({ id, options });
	}
	const pending = await consume(ticket, kind);
	check(pending, "The challenge expired. Please start again.");
	const response = parse(fields.response);
	check(typeof response?.id === "string" && response.id.length <= 2048);
	const expected = { response, expectedChallenge: pending.challenge, expectedOrigin: origin, expectedRPID: hostname, requireUserVerification: true };
	const failed = () => {
		throw new HttpError(403, "invalid_passkey", "Passkey verification failed.");
	};
	if (pending.staff && !confirm) {
		check(kind === "register" || self?.id === pending.staff);
		const result = await verifyRegistrationResponse(expected).catch(failed);
		check(result.verified && result.registrationInfo);
		const key = result.registrationInfo.credential;
		const added = await db
			.prepare(
				`INSERT OR IGNORE INTO portal_keys SELECT ?1,?2,?3,?4,?5
			WHERE ?6='backup' OR NOT EXISTS (SELECT 1 FROM portal_keys WHERE staff=?2)`,
			)
			.bind(key.id, pending.staff, base64url(key.publicKey), key.counter, now(), kind)
			.run();
		check(added.meta.changes, "Already registered.");
		return json({ next: kind === "backup" ? "/portal/passkeys" : "/portal/staff?registered=1" });
	}
	const key = await db.prepare("SELECT * FROM portal_keys WHERE id=?").bind(response.id).first<{ staff: string; public_key: string; counter: number }>();
	if (!key || (confirm && (self?.id !== key.staff || pending.staff !== key.staff))) return failed();
	const result = await verifyAuthenticationResponse({
		...expected,
		credential: { id: response.id, publicKey: fromBase64url(key.public_key), counter: key.counter },
	}).catch(failed);
	if (!result.verified) return failed();
	const updated = await db
		.prepare("UPDATE portal_keys SET counter=? WHERE id=? AND counter=?")
		.bind(result.authenticationInfo.newCounter, response.id, key.counter)
		.run();
	if (!updated.meta.changes) return failed();
	if (confirm) {
		const approval = randomToken();
		await db
			.prepare("INSERT INTO portal_challenges VALUES (?,?,?,?,?,?)")
			.bind(approval, session, key.staff, kind.replace("confirm-", "approved-"), origin, now() + 60)
			.run();
		return json({ approval });
	}
	return login(key.staff);
}
