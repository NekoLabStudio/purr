import { hmacHex } from "./crypto";
import type { Env } from "./env";
import { HttpError } from "./http";
import { DAY } from "./time";

export const emailDefaults = { MAX_PLAYER_EMAILS_PER_HOUR: 30, MAX_PLAYER_EMAILS_PER_DAY: 100 };

export function connectionHash(env: Env, connection: string) {
	return hmacHex(env.SESSION_SECRET, "email-connection:" + connection);
}

// Count website attempts before checking the address, including unknown addresses.
// Separate staff enrolment so a busy player network can still enrol a colleague.
export async function allowWebAttempt(env: Env, connection: string, staff: boolean, time: number) {
	const result = await env.DB.prepare(
		`INSERT INTO email_events SELECT ?1,?2,?3
		 WHERE (SELECT COUNT(*) FROM email_events WHERE category=?1 AND connection=?2 AND at>?4)<3
		   AND (SELECT COUNT(*) FROM email_events WHERE category=?1 AND connection=?2 AND at>?5)<10`,
	)
		.bind(staff ? "invite" : "website", connection, time, time - 900, time - DAY)
		.run();
	return result.meta.changes === 1;
}

// One atomic reservation across all processes and regions. Keep the reservation on
// transport errors since the provider may already have accepted the message.
export async function reserveEmail(env: Env, connection: string, staff: boolean, time: number) {
	const hourly = staff ? 5 : (env.MAX_PLAYER_EMAILS_PER_HOUR ?? emailDefaults.MAX_PLAYER_EMAILS_PER_HOUR);
	const daily = staff ? 10 : (env.MAX_PLAYER_EMAILS_PER_DAY ?? emailDefaults.MAX_PLAYER_EMAILS_PER_DAY);
	const result = await env.DB.prepare(
		`INSERT INTO email_events SELECT ?1,?2,?3
		 WHERE (SELECT COUNT(*) FROM email_events WHERE category=?1 AND at>?4)<?6
		   AND (SELECT COUNT(*) FROM email_events WHERE category=?1 AND at>?5)<?7
		   AND (SELECT COUNT(*) FROM email_events WHERE category=?1 AND connection=?2 AND at>?4)<10
		   AND (SELECT COUNT(*) FROM email_events WHERE category=?1 AND connection=?2 AND at>?5)<20`,
	)
		.bind(staff ? "staff" : "player", connection, time, time - 3600, time - DAY, hourly, daily)
		.run();
	if (!result.meta.changes) throw new HttpError(429, "rate_limited", "Too many email requests. Try again later.");
}
