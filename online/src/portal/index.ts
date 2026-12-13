import { backups } from "../backups";
import type { Env } from "../env";
import { findIdentityAccount, identityHash, listProviders } from "../identities";
import { chooseDisplayName, deleteAccount, findAccount } from "../accounts";
import { listActivity, recordActivity } from "../activity";
import { listGrants, revokeGrant } from "../guests";
import { listSaves } from "../saves";
import { hmacHex, randomToken } from "../crypto";
import { startEmail, verifyEmailCode } from "../email_codes";
import { boundedBody, HttpError, json } from "../http";
import { now } from "../time";
import { check } from "./validation";
import { admin } from "./admin";
import { enrol, keyButton, keys, passkey, requireApproval, roles, team, type Staff } from "./staff";
import { asset, brand, branding, card, e, form, hidden, input, page, saveBrand, table } from "./view";

async function player(env: Env, id: string, section: string, f?: Record<string, string>) {
	const caller = { accountId: id, scope: "account" as const };
	if (f) {
		if (section === "account") await chooseDisplayName(env, id, f.display_name);
		else if (section === "devices") await revokeGrant(env, caller, f.id);
		else {
			check(section === "delete_account" && f.confirm === "DELETE", "Type DELETE to confirm.");
			await deleteAccount(env, id);
		}
		return "";
	}
	if (section === "activity") return card("Recent activity", table((await listActivity(env, id)).activity));
	if (section === "devices") {
		const { grants } = await listGrants(env, caller);
		return card(
			"Remembered devices",
			grants.map((g) => form("devices", hidden("id", g.id) + e(g.device_label), "Forget device", true)).join("") || "No devices remember this profile.",
		);
	}
	if (section === "delete_account")
		return card(
			"Delete permanently",
			form(
				"delete_account",
				"<p>This removes your account, cloud saves and linked sign-ins across all games on this service. This cannot be undone. Active bans remain until they expire.</p>" +
					input("confirm", "", "text", "Type DELETE to confirm", "required autocomplete=off"),
				"Delete my account",
				true,
			),
		);
	const account = await findAccount(env, id);
	const names = { device: "Device", steam: "Steam", game_center: "Game Center", play_games: "Google Play Games", email: "Email" };
	return (
		card("Profile", `<p>Account ID · ${e(id)}</p>` + form("account", input("display_name", account?.display_name), "Save name")) +
		card(
			"Connected accounts",
			(await listProviders(env, id)).map((p) => `<p>✓ ${e(names[p])}</p>`).join("") + "<p>Connect another platform by linking the same email in your game.</p>",
		) +
		card("Cloud saves", table((await listSaves(env, id)).map(({ game, slot, version, size, saved_at }) => ({ game, slot, version, size, saved_at }))))
	);
}

export async function portal(request: Request, env: Env, deployment: Env, ctx?: Pick<ExecutionContext, "waitUntil">) {
	const url = new URL(request.url);
	const section = url.pathname.slice("/portal/".length);
	const post = request.method === "POST";
	if (!post && ["font", "logo"].includes(section)) return asset(env, section);
	const b = await brand(env);
	try {
		if (post && request.headers.get("origin") !== url.origin) throw new HttpError(403, "forbidden", "Submit the form from this site.");
		check(post || request.method === "GET");
		const max = section === "branding" ? 540000 : ["start", "invite", "verify", "enrol"].includes(section) ? 4096 : 64000;
		const data = post
			? await (await boundedBody(request, max)).formData().catch(() => {
					throw new HttpError(400, "invalid", "Invalid form data.");
				})
			: null;
		const fields: Record<string, string> = Object.create(null);
		data?.forEach((v, k) => {
			if (typeof v === "string") fields[k] = v;
		});
		const secure = url.protocol === "https:";
		check(secure || ["localhost", "127.0.0.1", "[::1]"].includes(url.hostname), "Use HTTPS for the account website.");
		const name = secure ? "__Host-purr" : "purr_local";
		const token = request.headers
			.get("cookie")
			?.split(/;\s*/)
			.find((c) => c.startsWith(name + "="))
			?.slice(name.length + 1);
		const hash = (t: string) => hmacHex(env.SESSION_SECRET, "portal:" + t);
		const cookie = (value: string) => `${name}=${value}; HttpOnly; SameSite=Strict; Path=/; Max-Age=${value ? 3600 : 0}${secure ? "; Secure" : ""}`;
		const redirect = (path: string, value?: string) =>
			new Response(null, {
				status: 303,
				headers: { location: path, "cache-control": "no-store", ...(value === undefined ? {} : { "set-cookie": cookie(value) }) },
			});
		const db = env.DB;
		const logout = async () => {
			if (token)
				await db
					.prepare("DELETE FROM portal_sessions WHERE token=?")
					.bind(await hash(token))
					.run();
			return redirect("/", "");
		};
		const login = async (staff: string | null, id: string | null, emailHash: string | null) => {
			const fresh = randomToken();
			if (token) await logout();
			await db
				.prepare("INSERT INTO portal_sessions VALUES (?,?,?,?,?)")
				.bind(await hash(fresh), staff, id, emailHash, now() + 3600)
				.run();
			if (!staff) return redirect("/portal/account", fresh);
			const result = json({ next: "/portal/passkeys" });
			result.headers.set("set-cookie", cookie(fresh));
			return result;
		};
		if (post && section === "logout") return logout();
		if (env.PLAYER_PORTAL === false && ["start", "verify", "account", "devices", "activity", "delete_account"].includes(section))
			throw new HttpError(404, "disabled", "The player website is disabled.");
		const session =
			token &&
			(await db
				.prepare(
					`SELECT staff,account_id FROM portal_sessions s WHERE token=? AND expires>?
			AND (staff IS NOT NULL OR EXISTS(SELECT 1 FROM identities i WHERE i.account_id=s.account_id AND i.identity_hash=s.email_hash AND i.provider='email'))`,
				)
				.bind(await hash(token), now())
				.first<{ staff: string | null; account_id: string | null }>());
		const staff = session && session.staff ? await db.prepare("SELECT id,label,role FROM portal_staff WHERE id=?").bind(session.staff).first<Staff>() : null;
		if (post && section === "key") return await passkey(env, request, fields, b.name, staff, token ? await hash(token) : "", (id) => login(id, null, null));
		if (!post && section === "staff")
			return page(
				b,
				"staff_sign_in",
				card(
					"Staff access",
					(url.searchParams.has("registered") ? "<p>Passkey registered. Sign in to continue.</p>" : "") + keyButton("login", "Sign in with a passkey"),
				) +
					`<details><summary>First time here?</summary>${form("invite", input("email", "", "email", "Invited email", "required autocomplete=email"), "Verify invitation")}</details>` +
					(env.PLAYER_PORTAL === false ? "" : '<a href="/">Player sign-in</a>'),
			);
		if (post && ["start", "invite"].includes(section)) {
			const invite = section === "invite";
			const sent = await startEmail(env, request, fields.email, b.name, invite ? "enrol" : "portal", ctx);
			return page(
				b,
				"check_your_email",
				card(
					"Enter the six-digit code",
					"<p>We sent a sign-in code. Allow a few minutes for delivery.</p>" +
						form(
							invite ? "enrol" : "verify",
							hidden("challenge", sent.challenge) +
								hidden("email", fields.email) +
								input("code", "", "text", "Code for " + fields.email, 'required inputmode="numeric" autocomplete="one-time-code" pattern="[0-9]{6}" autofocus'),
							"Continue",
						),
				) + '<a href="/">Start again</a>',
			);
		}
		if (post && section === "enrol") return page(b, "staff_registration", card("Set up a passkey", await enrol(env, request, fields)));
		if (post && section === "verify") {
			const email = await verifyEmailCode(env, request, fields.email, fields.challenge, fields.code, "portal");
			const account = await findIdentityAccount(env, "email", email);
			check(account, "No player account is linked to this address. Add your email in the game first.");
			await db.prepare("UPDATE accounts SET last_seen_at=? WHERE id=?").bind(now(), account.id).run();
			await recordActivity(env, account.id, "signed_in", { provider: "email" });
			return login(null, account.id, await identityHash(env.IDENTITY_SECRET, "email", email));
		}
		if (!staff && env.PLAYER_PORTAL === false) {
			if (post) throw new HttpError(403, "forbidden", "Staff sign-in required.");
			return redirect("/portal/staff");
		}
		if (!session || (!staff && !session.account_id)) {
			if (post) throw new HttpError(403, "forbidden", "Sign in to continue.");
			return page(
				b,
				"sign_in",
				card(
					"Player sign-in",
					"<p>Use the email you linked in your game. We’ll send you a one-time code.</p>" +
						form("start", input("email", "", "email", "Email address", "required autocomplete=email"), "Send sign-in code"),
				) + '<a href="/portal/staff">Staff sign-in →</a>',
			);
		}
		const sections = staff
			? ["passkeys", ...roles[staff.role === "owner" ? "administrator" : staff.role]]
			: ["account", "devices", "activity", "delete_account"];
		if (!section && !post) return redirect("/portal/" + sections[0]);
		if (!sections.includes(section)) throw new HttpError(403, "forbidden", "This account does not have access to that page.");
		const f = post ? fields : undefined;
		if (staff && post && (["team", "integrations", "passkeys"].includes(section) || (section === "backups" && fields.action === "key"))) {
			await requireApproval(env, staff, await hash(token!), section, fields.approval);
		}
		let content = "";
		if (!staff) content = await player(env, session.account_id!, section, f);
		else if (section === "team") content = await team(env, staff, f);
		else if (section === "passkeys") {
			content = await keys(env, staff, f);
			if (post) return redirect("/portal/staff", "");
		} else if (section === "backups") {
			const result = await backups(deployment, staff.role === "owner", f);
			if (typeof result !== "string") return result;
			content = result;
		} else if (section === "branding") {
			const file = data?.get("logo");
			if (post) await saveBrand(env, fields, file && typeof file !== "string" ? file : null);
			else content = branding(b);
		} else content = await admin(env, section, url.searchParams, f);
		if (post) return section === "delete_account" ? logout() : redirect(url.pathname + "?saved=1");
		return page(b, section, (url.searchParams.has("saved") ? '<p role="status">Changes saved.</p>' : "") + content, sections);
	} catch (error) {
		if (!(error instanceof HttpError) || section === "key") throw error;
		return page(b, "unable_to_continue", card(error.message, '<a href="/">Return to your account</a>'), [], error.status);
	}
}
