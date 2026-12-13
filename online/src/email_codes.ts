// Proving an email address: a 6-digit code sent to it, valid for ten minutes and single use.
//
// - Each code has a purpose: "sign_in" (signing in, adding or changing an address), "portal"
//   (the player website), "enrol" (registering a staff passkey) or "guest"
//   (a host device loading and saving a guest's games). A code only works for its own purpose,
//   so a code typed on someone else's device can never sign them in to the account.
// - Asking for a code returns a challenge, which the same device must send back with the code:
//   codes for the same address don't cancel each other, and guesses are counted per challenge.
// - Game codes share one address limit. Website and staff codes each have a separate,
//   tighter limit. All player deliveries share a rolling budget across the instance.
// - The service stores only keyed hashes of addresses, challenges, codes and connections.

import type { Env } from "./env";
import { hmacHex, randomToken, timingSafeEqual } from "./crypto";
import { allowWebAttempt, connectionHash, reserveEmail } from "./email_budget";
import { sendEmail } from "./email";
import { renderEmail } from "./email_templates";
import { HttpError } from "./http";
import { identityHash, requireGame } from "./identities";
import { DAY, now } from "./time";

export type CodePurpose = "sign_in" | "guest" | "portal" | "enrol";

export const EMAIL_CODE_LIFETIME = 600;
const MAX_ATTEMPTS = 5;
const RESEND_AFTER = 60;
const MAX_CODES_PER_DAY = 8;
const MAX_TRIES_PER_DAY = MAX_CODES_PER_DAY * MAX_ATTEMPTS;
const MAX_EMAIL_LENGTH = 254;

// The address as stored (hashed): trimmed and lower-cased. Strict on purpose: one "@", a dot in
// the domain, no spaces, quotes, angle brackets or control characters, so nothing a driver puts
// in a header can be bent into another one.
export function normaliseEmail(input: unknown): string {
	const email = typeof input === "string" ? input.trim().toLowerCase() : "";
	const valid =
		email.length > 0 &&
		email.length <= MAX_EMAIL_LENGTH &&
		/^[a-z0-9.!#$%&'*+/=?^_`{|}~-]{1,64}@[a-z0-9-]+(\.[a-z0-9-]+)+$/.test(email) &&
		!email.startsWith(".") &&
		!email.includes("..");
	if (!valid) {
		throw new HttpError(400, "bad_email", "That doesn't look like an email address.");
	}
	return email;
}

// The original table accepts sign_in and guest. Distinct HMAC domains separate the two
// browser purposes without migrating or invalidating codes already sent to games.
function browserCode(purpose: CodePurpose) {
	return purpose === "portal" || purpose === "enrol";
}

function challengeHash(env: Env, challenge: string, purpose: CodePurpose): Promise<string> {
	return hmacHex(env.SESSION_SECRET, `${browserCode(purpose) ? purpose : "email"}-challenge:${challenge}`);
}

function codeHash(env: Env, challengeHashValue: string, code: string): Promise<string> {
	return hmacHex(env.SESSION_SECRET, `email-code:${challengeHashValue}:${code}`);
}

// Six uniformly random digits.
function randomDigits(): string {
	const limit = 4_294_000_000; // The largest multiple of 1,000,000 below 2^32.
	for (;;) {
		const [value] = crypto.getRandomValues(new Uint32Array(1));
		if (value < limit) {
			return String(value % 1_000_000).padStart(6, "0");
		}
	}
}

async function limit(limiter: RateLimit, key: string, message: string): Promise<void> {
	const { success } = await limiter.limit({ key });
	if (!success) {
		throw new HttpError(429, "rate_limited", message);
	}
}

// Who's asking, for limits per connection: the IPv4 address, or an IPv6 address's /64 (one
// connection usually has a whole /64 to pick addresses from).
export function connectionKey(request: Request): string {
	const address = request.headers.get("cf-connecting-ip") ?? "unknown";
	if (!address.includes(":")) {
		return address;
	}
	const [head, tail = ""] = address.toLowerCase().split("::");
	const left = head ? head.split(":") : [];
	const right = tail ? tail.split(":") : [];
	const groups = [...left, ...Array(Math.max(0, 8 - left.length - right.length)).fill("0"), ...right];
	return (
		groups
			.slice(0, 4)
			.map((group) => group.replace(/^0+(?=.)/, ""))
			.join(":") + "::/64"
	);
}

export const staffHash = (env: Env, email: string) => hmacHex(env.PORTAL_SECRET ?? env.SESSION_SECRET, "staff:" + normaliseEmail(email));

// Separate address counters so that website activity cannot be inferred from a
// game's cooldown, and player requests cannot lock staff out of enrolment.
function addressKey(env: Env, email: string, purpose: CodePurpose) {
	return browserCode(purpose) ? hmacHex(env.IDENTITY_SECRET, purpose + ":" + email) : identityHash(env.IDENTITY_SECRET, "email", email);
}

async function eligible(env: Env, email: string, staff: boolean) {
	if (staff) {
		const hash = await staffHash(env, email);
		const owner = env.ADMIN_EMAIL && hash === (await staffHash(env, env.ADMIN_EMAIL));
		const person = await env.DB.prepare("SELECT EXISTS(SELECT 1 FROM portal_keys WHERE staff=portal_staff.id) AS active FROM portal_staff WHERE email_hash=?")
			.bind(hash)
			.first<{ active: number }>();
		return person ? !person.active : Boolean(owner && !(await env.DB.prepare("SELECT 1 FROM portal_staff WHERE role='owner'").first()));
	}
	for (const secret of [env.IDENTITY_SECRET, env.IDENTITY_SECRET_PREVIOUS]) {
		if (
			secret &&
			(await env.DB.prepare("SELECT 1 FROM identities WHERE provider='email' AND identity_hash=?")
				.bind(await identityHash(secret, "email", email))
				.first())
		)
			return true;
	}
	return false;
}

// Sends a code to the address and returns the challenge to verify it with. Answers the same
// whether or not the address has an account.
export async function startEmail(
	env: Env,
	request: Request,
	emailInput: unknown,
	gameId: string,
	purpose: CodePurpose,
	ctx?: Pick<ExecutionContext, "waitUntil">,
): Promise<{ sent: true; challenge: string; expires_at: number }> {
	const game = browserCode(purpose) ? { name: gameId } : requireGame(env, gameId);
	const email = normaliseEmail(emailInput);
	if (env.EMAIL_DRIVER === "log" && !["localhost", "127.0.0.1", "[::1]"].includes(new URL(request.url).hostname)) {
		throw new HttpError(501, "not_configured", 'The "log" email driver is for local development only.');
	}
	const challenge = randomToken(24);
	const time = now();
	const result = { sent: true as const, challenge, expires_at: time + EMAIL_CODE_LIFETIME };
	const connection = connectionKey(request);
	async function deliver() {
		const staff = purpose === "enrol";
		await limit(env.EMAIL_LIMITER, (staff ? "invite:" : "connection:") + connection, "Too many codes from here; try again in a minute.");
		const hash = await connectionHash(env, connection);
		if (browserCode(purpose) && (!(await allowWebAttempt(env, hash, staff, time)) || !(await eligible(env, email, staff)))) return;
		await issue(env, email, gameId, game.name || gameId, purpose, hash, challenge, time);
	}
	if (browserCode(purpose)) {
		// Always return an independent, indistinguishable challenge. No address-dependent
		// lookup, delivery failure or throttling affects the browser response.
		const task = deliver().catch((error) => {
			if (!(error instanceof HttpError && error.status === 429)) console.error("Website email delivery failed");
		});
		if (ctx) ctx.waitUntil(task);
		else await task;
	} else await deliver();
	return result;
}

async function issue(env: Env, email: string, gameId: string, name: string, purpose: CodePurpose, connection: string, challenge: string, time: number) {
	const emailHash = await addressKey(env, email, purpose);
	// The address's limits, checked and counted in one statement, so requests at the same moment
	// can't all slip through.
	const counted = await env.DB.prepare(
		`INSERT INTO email_limits (email_hash, day_started_at, last_sent_at, codes_today, tries_today) VALUES (?1, ?2, ?2, 1, 0)
		 ON CONFLICT (email_hash) DO UPDATE SET
		   codes_today = CASE WHEN day_started_at <= ?2 - ?4 THEN 1 ELSE codes_today + 1 END,
		   tries_today = CASE WHEN day_started_at <= ?2 - ?4 THEN 0 ELSE tries_today END,
		   day_started_at = CASE WHEN day_started_at <= ?2 - ?4 THEN ?2 ELSE day_started_at END,
		   last_sent_at = ?2
		 WHERE last_sent_at <= ?2 - ?5 AND (day_started_at <= ?2 - ?4 OR codes_today < ?3)
		 RETURNING codes_today`,
	)
		.bind(emailHash, time, browserCode(purpose) ? 4 : MAX_CODES_PER_DAY, DAY, browserCode(purpose) ? 120 : RESEND_AFTER)
		.first();
	if (!counted) {
		throw new HttpError(429, "rate_limited", "That address was just sent a code, or has had too many today; try again later.");
	}

	const release = env.DB.prepare("UPDATE email_limits SET codes_today=codes_today-1, last_sent_at=0 WHERE email_hash=? AND last_sent_at=?").bind(
		emailHash,
		time,
	);
	try {
		await reserveEmail(env, connection, purpose === "enrol", time);
	} catch (error) {
		// A full instance budget must not consume the address's own allowance.
		await env.DB.batch([release, env.DB.prepare("DELETE FROM email_limits WHERE email_hash=? AND codes_today=0 AND tries_today=0").bind(emailHash)]);
		throw error;
	}
	const code = randomDigits();
	const challengeHashValue = await challengeHash(env, challenge, purpose);
	const expires_at = time + EMAIL_CODE_LIFETIME;
	await env.DB.prepare("INSERT INTO email_codes (challenge_hash, email_hash, purpose, code_hash, attempts, expires_at) VALUES (?, ?, ?, ?, 0, ?)")
		.bind(challengeHashValue, emailHash, browserCode(purpose) ? "sign_in" : purpose, await codeHash(env, challengeHashValue, code), expires_at)
		.run();
	try {
		const values = { code, game: name, minutes: String(EMAIL_CODE_LIFETIME / 60) };
		await sendEmail(env, { to: email, ...(await renderEmail(purpose, browserCode(purpose) ? "" : gameId, values)) });
	} catch (error) {
		// Not sent: the code can't be used, and it doesn't count against the address.
		await env.DB.batch([env.DB.prepare("DELETE FROM email_codes WHERE challenge_hash = ?").bind(challengeHashValue), release]);
		throw error;
	}
}

// Checks a code for its purpose and uses it up: the address, normalised, if it's right.
export async function verifyEmailCode(
	env: Env,
	request: Request,
	emailInput: unknown,
	challengeInput: unknown,
	codeInput: unknown,
	purpose: CodePurpose,
): Promise<string> {
	await limit(env.VERIFY_LIMITER, `connection:${connectionKey(request)}`, "Too many tries from here; try again in a minute.");
	const email = normaliseEmail(emailInput);
	const challenge = typeof challengeInput === "string" ? challengeInput : "";
	const code = typeof codeInput === "string" ? codeInput.replace(/\s/g, "") : "";
	const wrong = new HttpError(400, "wrong_code", "That code is wrong or has expired. Ask for a new one if it keeps failing.");
	if (!/^\d{6}$/.test(code) || challenge.length === 0 || challenge.length > 64) {
		throw wrong;
	}
	const emailHash = await addressKey(env, email, purpose);
	const challengeHashValue = await challengeHash(env, challenge, purpose);
	const time = now();

	// Every try counts against the address's day and the code's attempts before the code is
	// compared, each in one statement, so tries sent all at once can't get past either limit.
	const allowed = await env.DB.prepare(
		`UPDATE email_limits SET
		   tries_today = CASE WHEN day_started_at <= ?2 - ?4 THEN 1 ELSE tries_today + 1 END,
		   codes_today = CASE WHEN day_started_at <= ?2 - ?4 THEN 0 ELSE codes_today END,
		   day_started_at = CASE WHEN day_started_at <= ?2 - ?4 THEN ?2 ELSE day_started_at END
		 WHERE email_hash = ?1 AND (day_started_at <= ?2 - ?4 OR tries_today < ?3) RETURNING tries_today`,
	)
		.bind(emailHash, time, MAX_TRIES_PER_DAY, DAY)
		.first();
	if (!allowed) {
		throw wrong;
	}
	const row = await env.DB.prepare(
		`UPDATE email_codes SET attempts = attempts + 1
		 WHERE challenge_hash = ? AND email_hash = ? AND purpose = ? AND expires_at > ? AND attempts < ? RETURNING code_hash`,
	)
		.bind(challengeHashValue, emailHash, browserCode(purpose) ? "sign_in" : purpose, time, MAX_ATTEMPTS)
		.first<{ code_hash: string }>();
	if (!row || !timingSafeEqual(row.code_hash, await codeHash(env, challengeHashValue, code))) {
		throw wrong;
	}
	// Single use: only the request that deletes the row gets through.
	const used = await env.DB.prepare("DELETE FROM email_codes WHERE challenge_hash = ? AND code_hash = ?").bind(challengeHashValue, row.code_hash).run();
	if (used.meta.changes !== 1) {
		throw wrong;
	}
	return email;
}
