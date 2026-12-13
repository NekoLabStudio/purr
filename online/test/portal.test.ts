import { beforeEach, it, expect, vi } from "vitest";
import { call, callJson, emailAccount, testEnv } from "./helpers";
import { hmacHex, randomToken } from "../src/crypto";
import worker from "../src/index";
import { now } from "../src/time";

beforeEach(async () => {
	for (const table of ["portal_settings", "portal_staff", "email_limits", "email_codes", "accounts"]) {
		await testEnv.DB.prepare("DELETE FROM " + table).run();
	}
});

const post = (section: string, fields: Record<string, string>, cookie = "", origin = "http://localhost") =>
	call("POST", "/portal/" + section, {
		raw: new URLSearchParams(fields).toString(),
		headers: { cookie, origin, "content-type": "application/x-www-form-urlencoded" },
	});
const get = (section: string, cookie: string) => call("GET", "/portal/" + section, { headers: { cookie } });

async function session(role: string) {
	const id = crypto.randomUUID(),
		token = randomToken();
	await testEnv.DB.prepare("INSERT INTO portal_staff VALUES (?,?,?,?)").bind(id, id, "Name", role).run();
	await testEnv.DB.prepare("INSERT INTO portal_sessions VALUES (?,?,NULL,NULL,?)")
		.bind(await hmacHex(testEnv.SESSION_SECRET, "portal:" + token), id, now() + 300)
		.run();
	return { id, cookie: "purr_local=" + token };
}

async function approved(section: string, fields: Record<string, string>, cookie: string) {
	const approval = randomToken();
	const token = await hmacHex(testEnv.SESSION_SECRET, "portal:" + cookie.split("=")[1]);
	await testEnv.DB.prepare("INSERT INTO portal_challenges SELECT ?,token,staff,?,'http://localhost',? FROM portal_sessions WHERE token=?")
		.bind(approval, "approved-" + section, now() + 60, token)
		.run();
	return post(section, { ...fields, approval }, cookie);
}

it("keeps web codes and sessions separate from the game, and deletes only the signed-in player's account", async () => {
	const { email, token } = await emailAccount();
	await testEnv.DB.prepare("UPDATE email_limits SET last_sent_at=0").run();
	const log = vi.spyOn(console, "log").mockImplementation(() => {});
	const start = await post("start", { email });
	const challenge = /name="challenge" value="([^"]+)"/.exec(await start.text())![1];
	const code = /\d{6}/.exec(log.mock.calls[0][0].split(": ")[1])![0];
	log.mockRestore();
	const fields = { email, challenge, code };
	expect((await post("enrol", fields)).status).toBe(400);
	expect((await callJson("POST", "/auth/email/verify", { body: fields })).status).toBe(400);
	const response = await post("verify", fields);
	expect(response.status).toBe(303);
	const cookie = response.headers.get("set-cookie")!;
	expect(cookie).toContain("HttpOnly");
	expect(await (await get("account", cookie)).text()).toContain("Connected accounts");
	expect((await post("team", { email, role: "administrator", label: "A" }, cookie)).status).toBe(403);
	expect((await post("delete_account", { confirm: "DELETE" }, cookie, "https://other.example")).status).toBe(403);
	expect((await post("delete_account", { confirm: "DELETE" }, cookie)).status).toBe(303);
	expect((await call("GET", "/account", { token })).status).toBe(401);
});

it("checks permissions on reads and writes and immediately revokes existing staff sessions", async () => {
	const admin = await session("owner"),
		mod = await session("moderator");
	expect((await get("moderation", mod.cookie)).status).toBe(200);
	expect((await get("games", mod.cookie)).status).toBe(403);
	expect((await post("games", { game: "example" }, mod.cookie)).status).toBe(403);
	expect((await approved("team", { id: mod.id, revoke: "1" }, admin.cookie)).status).toBe(303);
	expect((await post("moderation", { action: "ban", id: "example", days: "1" }, mod.cookie)).status).toBe(403);
	expect((await approved("team", { id: admin.id, revoke: "1" }, admin.cookie)).status).toBe(400);
});

it("applies game, branding and live settings without changing the deployment", async () => {
	const { cookie } = await session("administrator");
	for (const page of ["team", "passkeys", "feedback", "crashes", "games", "settings", "branding", "leaderboards", "moderation", "live_config"]) {
		expect((await get(page, cookie)).status, page).toBe(200);
	}
	expect((await post("games", { game: "new", name: "New", lobbies: "false" }, cookie)).status).toBe(303);
	expect((await post("live_config", { game: "new", key: "flag", value: "true" }, cookie)).status).toBe(303);
	expect((await callJson("GET", "/live-config/new")).body.values[0].value).toBe(true);
	expect(testEnv.GAMES.new).toBeUndefined();
	expect((await post("branding", { name: "<Studio>", welcome: "Hello", paper: "#ffaaaa", accent: "#112233", ink: "#000000" }, cookie)).status).toBe(303);
	expect(await (await call("GET", "/")).text()).toContain("&lt;Studio&gt;");
});

it("issues single-use passkey challenges and requires a staff invitation for registration", async () => {
	expect((await post("key", { kind: "register", ticket: "missing" })).status).toBe(400);
	const staffPage = await get("staff", "");
	expect(staffPage.headers.get("content-security-policy")).toContain("connect-src 'self'");
	const res = await post("key", { kind: "login" });
	const { id, options } = (await res.json()) as any;
	expect(options.userVerification).toBe("required");
	expect((await post("key", { kind: "login", ticket: id, response: '{"id":"unknown"}' })).status).toBe(403);
	expect((await post("key", { kind: "login", ticket: id, response: '{"id":"unknown"}' })).status).toBe(400);
});

it("keeps credentials write-only and restores the original deployment bindings", async () => {
	const { cookie } = await session("administrator");
	const secret = "new-test-key";
	expect((await approved("integrations", { STEAM_WEB_API_KEY: secret }, cookie)).status).toBe(303);
	const { configured } = await import("../src/portal/settings");
	expect((await configured(testEnv)).STEAM_WEB_API_KEY).toBe(secret);
	expect(await (await get("integrations", cookie)).text()).not.toContain(secret);
	expect(JSON.stringify(await testEnv.DB.prepare("SELECT * FROM portal_settings").all())).not.toContain(secret);
	expect((await approved("integrations", { reset: "1" }, cookie)).status).toBe(303);
	expect((await configured(testEnv)).STEAM_WEB_API_KEY).toBe(testEnv.STEAM_WEB_API_KEY);
});

it("silently drops unknown website addresses and uninvited staff without issuing a code", async () => {
	const log = vi.spyOn(console, "log").mockImplementation(() => {});
	try {
		for (const path of ["start", "invite"]) {
			const response = await post(path, { email: "unknown@example.org" });
			expect(response.status).toBe(200);
			expect(await response.text()).toMatch(/name="challenge" value="[\w-]{32}"/);
		}
		expect(log.mock.calls.filter(([v]) => String(v).startsWith("[email]"))).toHaveLength(0);
		for (const table of ["accounts", "portal_staff", "email_limits", "email_codes"]) {
			expect(await testEnv.DB.prepare("SELECT 1 FROM " + table).first()).toBeNull();
		}
	} finally {
		log.mockRestore();
	}
});

it("limits all website requests on one IPv6 network even if the addresses change", async () => {
	const { email } = await emailAccount();
	const log = vi.spyOn(console, "log").mockImplementation(() => {});
	try {
		const attempt = (i: number) =>
			call("POST", "/portal/start", {
				raw: new URLSearchParams({ email: i >= 4 ? email : "unknown" + i + "@example.org" }).toString(),
				headers: { origin: "http://localhost", "cf-connecting-ip": "2001:db8:42:8::" + i, "content-type": "application/x-www-form-urlencoded" },
			});
		for (let i = 1; i <= 4; i++) {
			const response = await attempt(i);
			expect(response.status).toBe(200);
		}
		expect(log.mock.calls.filter(([v]) => String(v).startsWith("[email]"))).toHaveLength(0);
		await testEnv.DB.prepare("UPDATE email_events SET at=at-901 WHERE category='website'").run();
		expect((await attempt(5)).status).toBe(200);
		expect((await post("start", { email })).status).toBe(200);
		expect(log.mock.calls.filter(([v]) => String(v).startsWith("[email]"))).toHaveLength(1);
		expect(JSON.stringify(await testEnv.DB.prepare("SELECT * FROM email_events").all())).not.toContain("2001:db8");
	} finally {
		log.mockRestore();
	}
});

it("shares a rolling player email budget across games and web, reserving staff capacity", async () => {
	const owner = await session("owner");
	const { email } = await emailAccount();
	await post("settings", { MAX_PLAYER_EMAILS_PER_HOUR: "2", MAX_PLAYER_EMAILS_PER_DAY: "3" }, owner.cookie);
	const log = vi.spyOn(console, "log").mockImplementation(() => {});
	try {
		const start = (n: number) => call("POST", "/auth/email/start", { body: { game: "test", email: "player" + n + "@example.org" } });
		const burst = await Promise.all(Array.from({ length: 7 }, (_, i) => start(i)));
		expect(burst.filter((r) => r.status === 200)).toHaveLength(1);
		expect(burst.filter((r) => r.status === 429)).toHaveLength(6);
		expect((await post("start", { email })).status).toBe(200);
		expect(log.mock.calls.filter(([v]) => String(v).startsWith("[email]"))).toHaveLength(1);
		const staff = "new-staff@example.org";
		expect((await approved("team", { email: staff, label: "Staff", role: "support" }, owner.cookie)).status).toBe(303);
		await post("invite", { email: staff });
		expect(log.mock.calls.filter(([v]) => String(v).startsWith("[email]"))).toHaveLength(2);
		await testEnv.DB.prepare("UPDATE email_events SET at=at-3601").run();
		expect((await start(8)).status).toBe(200);
		expect((await start(9)).status).toBe(429);
		await testEnv.DB.prepare("UPDATE email_events SET at=at-86401").run();
		expect((await start(10)).status).toBe(200);
	} finally {
		log.mockRestore();
	}
});

it("defaults to no indexing, allows only public sign-in and keeps staff available in staff-only mode", async () => {
	const admin = await session("administrator");
	const { token, id } = await emailAccount();
	await testEnv.DB.prepare("INSERT INTO portal_sessions VALUES (?,NULL,?,?,?)")
		.bind("example", id, "hash", now() + 300)
		.run();
	const home = () => call("GET", "/");
	expect((await home()).headers.get("x-robots-tag")).toContain("noindex");
	expect((await post("settings", { INDEX_PLAYER_PORTAL: "1" }, admin.cookie)).status).toBe(303);
	expect((await home()).headers.has("x-robots-tag")).toBe(false);
	for (const path of ["/portal/staff", "/portal/account", "/account", "/portal/logo"]) {
		const res = await call("GET", path, { token });
		expect(res.headers.get("x-robots-tag")).toContain("noindex");
		expect(res.headers.get("cache-control")).toBe("no-store");
	}
	expect((await post("settings", { PLAYER_PORTAL: "disabled", INDEX_PLAYER_PORTAL: "1" }, admin.cookie)).status).toBe(303);
	expect((await home()).headers.get("location")).toBe("/portal/staff");
	expect((await home()).headers.get("x-robots-tag")).toContain("noindex");
	expect(await testEnv.DB.prepare("SELECT 1 FROM portal_sessions WHERE account_id IS NOT NULL").first()).toBeNull();
	for (const path of ["start", "verify", "delete_account"]) expect((await post(path, {})).status).toBe(404);
	expect((await get("settings", admin.cookie)).status).toBe(200);
	expect((await call("GET", "/account", { token })).status).toBe(200);
});

it("requires fresh passkey approval for sensitive actions and ends sessions on key removal", async () => {
	const { cookie, id } = await session("owner");
	for (const section of ["team", "integrations", "passkeys", "backups"]) {
		expect((await post(section, { action: "key" }, cookie)).status).toBe(403);
	}
	expect((await post("key", { kind: "backup" }, cookie)).status).toBe(403);
	for (const key of ["first", "second"]) {
		await testEnv.DB.prepare("INSERT INTO portal_keys VALUES (?,?,?,0,?)").bind(key, id, "unused", now()).run();
	}
	expect((await approved("passkeys", { id: "first" }, cookie)).status).toBe(303);
	expect((await post("settings", {}, cookie)).status).toBe(403);
	expect(await testEnv.DB.prepare("SELECT id FROM portal_keys WHERE staff=?").bind(id).first("id")).toBe("second");
});

it("bounds JSON and login form bodies before parsing", async () => {
	expect((await post("start", { email: "x".repeat(5000) })).status).toBe(413);
	expect((await call("POST", "/auth/email/start", { raw: "x".repeat(524289) })).status).toBe(413);
});

it("finishes the website response independently of provider delivery", async () => {
	const { email } = await emailAccount();
	const pending: Promise<unknown>[] = [];
	let finish!: (r: Response) => void;
	const delivery = new Promise<Response>((resolve) => {
		finish = resolve;
	});
	const fetchSpy = vi.spyOn(globalThis, "fetch").mockReturnValue(delivery);
	try {
		const response = await worker.fetch(
			new Request("https://example.org/portal/start", {
				method: "POST",
				headers: { origin: "https://example.org" },
				body: new URLSearchParams({ email }),
			}),
			{ ...testEnv, EMAIL_DRIVER: "smtp2go", SMTP2GO_API_KEY: "test" },
			{ waitUntil: (task) => pending.push(task) },
		);
		expect(response.status).toBe(200);
		expect(pending).toHaveLength(1);
		expect(await response.text()).toContain("We sent a sign-in code");
	} finally {
		finish(Response.json({ data: { succeeded: 1 } }));
		await Promise.all(pending);
		fetchSpy.mockRestore();
	}
});
