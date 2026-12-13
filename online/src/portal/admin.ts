import type { Env, GameSettings } from "../env";
import { emailDefaults } from "../email_budget";
import { integrations } from "./integrations";
import { resetDisplayName } from "../accounts";
import { listActivity } from "../activity";
import { DAY, now } from "../time";
import { check } from "./validation";
import { configure, gameFields, limits, positive, recipients, rules } from "./settings";
import { area, card, date, e, form, hidden, input, label, select, table } from "./view";

type Fields = Record<string, string>;

function gameEditor(id: string, game: GameSettings) {
	const fields = Object.entries(gameFields)
		.map(([key, type]) => {
			const value = game[key as keyof GameSettings];
			if (type === "boolean") return select(key, ["", "true", "false"], value);
			if (type === "agreement") return select(key, ["", "majority", "all", "host"], value);
			return input(key, value, type === "number" ? "number" : "text", label(key) + (type.endsWith("s") ? " (comma separated)" : ""));
		})
		.join("");
	return (
		form(
			"games",
			input("game", id, "text", "Game ID", id ? "readonly" : 'required pattern="[a-z0-9_\\-]{1,64}"') + `<div class="grid">${fields}</div>`,
			id ? "Save changes" : "Add game",
		) +
		(id
			? form(
					"games",
					hidden("game", id) + hidden("remove", "1") + "<label><input type=checkbox required> Disable online access for this game</label>",
					"Remove game",
					true,
				)
			: "")
	);
}

function serviceEditor(env: Env) {
	const settings = { ...emailDefaults, ...env };
	return card(
		"Service defaults",
		form(
			"settings",
			select("PLAYER_PORTAL", ["enabled", "disabled"], env.PLAYER_PORTAL === false ? "disabled" : "enabled", "Player website") +
				"<p>Disabling the player website signs players out of the website. Staff and in-game access continue.</p>" +
				`<label><input type="checkbox" name="INDEX_PLAYER_PORTAL" value="1" ${env.INDEX_PLAYER_PORTAL === true ? "checked" : ""}> Allow search engines to index the public player sign-in page</label>` +
				"<p>Player email limits cover all games, guest codes and website sign-ins over the last hour and 24 hours. Staff invitations have a separate allowance.</p>" +
				'<div class="grid">' +
				limits.map((k) => input(k, settings[k], "number", label(k), "min=1")).join("") +
				"</div>" +
				recipients.map((k) => input(k, env[k], "email")).join("") +
				"<p>Automatic moderation rules use JSON. Clear a rule to turn it off.</p>" +
				rules.map((k) => area(k, JSON.stringify(env[k] ?? null, null, 2))).join("") +
				"<p>Inactive accounts and their saves are deleted after the number of days set above.</p>",
			"Save settings",
		),
	);
}

async function live(env: Env, f?: Fields) {
	const db = env.DB;
	if (f) {
		if (f.remove) {
			await db.prepare("DELETE FROM live_config WHERE id=?").bind(f.remove).run();
			return "";
		}
		check(Object.hasOwn(env.GAMES, f.game) && /^[A-Za-z0-9_./-]{1,64}$/.test(f.key));
		const time = (v: string) => (v ? Math.floor(Date.parse(v + "Z") / 1000) : null);
		const start = time(f.starts_at),
			end = time(f.ends_at);
		check(
			(start === null || Number.isFinite(start)) && (end === null || Number.isFinite(end)) && (start === null || end === null || start < end),
			"Check the UTC dates.",
		);
		let value;
		try {
			value = JSON.stringify(JSON.parse(f.value));
		} catch {
			value = JSON.stringify(f.value);
		}
		check(value.length <= 4096);
		const queries = [];
		if (start === null && end === null)
			queries.push(db.prepare("DELETE FROM live_config WHERE game=? AND key=? AND starts_at IS NULL AND ends_at IS NULL").bind(f.game, f.key));
		queries.push(
			db
				.prepare("INSERT INTO live_config (id,game,key,value,starts_at,ends_at,updated_at) VALUES (?,?,?,?,?,?,?)")
				.bind(crypto.randomUUID().replaceAll("-", ""), f.game, f.key, value, start, end, now()),
		);
		await db.batch(queries);
		return "";
	}
	const rows = await db
		.prepare("SELECT * FROM live_config ORDER BY game,key,starts_at")
		.all<{ id: string; game: string; key: string; value: string; starts_at: number; ends_at: number }>();
	return (
		card(
			"Publish a value",
			form(
				"live_config",
				select("game", Object.keys(env.GAMES)) +
					input("key", "", "text", "Key", "required") +
					area("value", "", "JSON or plain text") +
					'<div class="grid">' +
					input("starts_at", "", "datetime-local", "Start (UTC)") +
					input("ends_at", "", "datetime-local", "End (UTC)") +
					"</div>" +
					"<p>Leave both dates blank to replace the permanent value.</p>",
				"Publish",
			),
		) +
		rows.results
			.map((r) =>
				card(
					r.game + " / " + r.key,
					`<pre>${e(r.value)}</pre><p>${r.starts_at ? date(r.starts_at) : "Immediate"} · ${r.ends_at ? date(r.ends_at) : "No end date"}</p>` +
						form("live_config", hidden("remove", r.id), "Remove", true),
				),
			)
			.join("")
	);
}

async function moderation(env: Env, q: URLSearchParams, f?: Fields) {
	const db = env.DB;
	if (f) {
		check(f.id);
		switch (f.action) {
			case "ban":
			case "unban": {
				const until = f.action === "unban" ? 0 : f.days === "forever" ? 32503680000 : now() + DAY * positive(f.days);
				await db.prepare("UPDATE accounts SET banned_until=? WHERE id=?").bind(Math.min(32503680000, until), f.id).run();
				break;
			}
			case "reset_name":
				await resetDisplayName(env, f.id);
				break;
			case "dismiss_reports":
				await db.prepare("DELETE FROM reports WHERE reported_id=?").bind(f.id).run();
				break;
			case "test":
			case "untest":
				await db
					.prepare("UPDATE accounts SET test=? WHERE id=?")
					.bind(Number(f.action === "test"), f.id)
					.run();
				break;
			case "hide_scores":
			case "show_scores":
				await db
					.prepare("UPDATE scores SET hidden=? WHERE account_id=?")
					.bind(Number(f.action === "hide_scores"), f.id)
					.run();
				break;
			default:
				check(false);
		}
		return "";
	}
	const id = q.get("id");
	if (id) {
		const account = await db.prepare("SELECT id,display_name,banned_until,auto_bans,test,created_at FROM accounts WHERE id=?").bind(id).first();
		check(account, "Player not found.");
		const reports = await db
			.prepare("SELECT game,reason,details,automatic,actioned,reporter_id,created_at FROM reports WHERE reported_id=? ORDER BY created_at DESC LIMIT 100")
			.bind(id)
			.all();
		return (
			card(
				"Player",
				table([account]) +
					form(
						"moderation",
						hidden("id", id) +
							select("action", ["reset_name", "ban", "unban", "dismiss_reports", "test", "untest", "hide_scores", "show_scores"]) +
							input("days", "1", "text", "Ban duration in days or “forever”") +
							"<label><input type=checkbox required> Confirm this action</label>",
						"Apply",
					),
			) +
			card("Reports", table(reports.results)) +
			card("Recent activity", table((await listActivity(env, id)).activity))
		);
	}
	const search = q.get("search") || "";
	const rows = search
		? await db
				.prepare("SELECT id,display_name FROM accounts WHERE id=?1 OR instr(lower(display_name),lower(?1)) ORDER BY display_name LIMIT 100")
				.bind(search)
				.all()
		: await db
				.prepare(
					"SELECT a.id,a.display_name,count(*) AS n FROM accounts a JOIN reports r ON r.reported_id=a.id GROUP BY a.id ORDER BY max(r.created_at) DESC LIMIT 100",
				)
				.all();
	return (
		card("Find a player", `<form>${input("search", search, "search", "Name or account ID")}<button>Search</button></form>`) +
		card(
			search ? "Search results" : "Reported players",
			rows.results
				.map((r) => `<p><a href="?id=${encodeURIComponent(String(r.id))}">${e(r.display_name || r.id)}</a> ${r.n ? e(r.n) + " reports" : ""}</p>`)
				.join("") || "<p>No players found.</p>",
		)
	);
}

async function boards(env: Env, q: URLSearchParams, f?: Fields) {
	const db = env.DB;
	if (f) {
		if (f.id) {
			await db
				.prepare("UPDATE scores SET hidden=? WHERE game=? AND board=? AND account_id=?")
				.bind(Number(f.hidden === "1"), f.game, f.board, f.id)
				.run();
		} else {
			const min = f.min_score ? Number(f.min_score) : null,
				max = f.max_score ? Number(f.max_score) : null;
			check((min === null || Number.isSafeInteger(min)) && (max === null || Number.isSafeInteger(max)) && (min === null || max === null || max >= min));
			check(["never", "daily", "weekly", "monthly"].includes(f.reset) && ["higher", "lower"].includes(f.order));
			await db
				.prepare("UPDATE leaderboards SET higher_first=?,reset=?,min_score=?,max_score=? WHERE game=? AND id=?")
				.bind(Number(f.order === "higher"), f.reset, min, max, f.game, f.board)
				.run();
		}
		return "";
	}
	const game = q.get("game"),
		board = q.get("board");
	if (!game || !board) {
		const all = await db.prepare("SELECT game,id FROM leaderboards ORDER BY game,id").all<{ game: string; id: string }>();
		return card(
			"Boards",
			all.results
				.map((r) => `<p><a href="?game=${encodeURIComponent(r.game)}&amp;board=${encodeURIComponent(r.id)}">${e(r.game)} / ${e(r.id)}</a></p>`)
				.join("") || "Boards appear after the first score.",
		);
	}
	const b = await db.prepare("SELECT * FROM leaderboards WHERE game=? AND id=?").bind(game, board).first();
	check(b);
	const args = hidden("game", game) + hidden("board", board);
	const rows = await db
		.prepare(
			`SELECT s.account_id,a.display_name,a.test,a.banned_until,s.score,s.hidden,s.at FROM scores s JOIN accounts a ON a.id=s.account_id
		WHERE game=?1 AND board=?2 AND period=(SELECT max(period) FROM scores WHERE game=?1 AND board=?2) ORDER BY score ${b.higher_first ? "DESC" : "ASC"},at LIMIT 100`,
		)
		.bind(game, board)
		.all();
	return (
		card(
			game + " / " + board,
			form(
				"leaderboards",
				args +
					select("order", ["higher", "lower"], b.higher_first ? "higher" : "lower") +
					select("reset", ["never", "daily", "weekly", "monthly"], b.reset) +
					input("min_score", b.min_score, "number") +
					input("max_score", b.max_score, "number"),
				"Save board",
			),
		) +
		card(
			"Latest period",
			table(rows.results) +
				form(
					"leaderboards",
					args + input("id", "", "text", "Account ID", "required") + select("hidden", ["1", "0"], "1", "Hide scores (1 hides, 0 restores)"),
					"Apply",
				),
		)
	);
}

async function inbox(env: Env, section: string, q: URLSearchParams, f?: Fields) {
	const crashes = section === "crashes";
	const db = env.DB;
	if (f) {
		if (crashes) await db.batch(["crash_reports", "crash_groups"].map((t) => db.prepare(`DELETE FROM ${t} WHERE game=? AND signature=?`).bind(f.game, f.id)));
		else await db.prepare("DELETE FROM feedback WHERE id=?").bind(f.id).run();
		return "";
	}
	const version = q.get("version") || "",
		game = q.get("game") || "",
		category = q.get("category") || "";
	const filter = card(
		"Filter",
		`<form><div class="grid">${input("game", game)}${input("version", version)}${crashes ? "" : input("category", category)}</div><button>Filter</button></form>`,
	);
	const rows = crashes
		? await db
				.prepare(
					`SELECT * FROM crash_groups c WHERE (?1='' OR game=?1) AND (?2='' OR EXISTS
		(SELECT 1 FROM crash_reports r WHERE r.game=c.game AND r.signature=c.signature AND r.version=?2)) ORDER BY count DESC,last_seen_at DESC LIMIT 100`,
				)
				.bind(game, version)
				.all()
		: await db
				.prepare("SELECT * FROM feedback WHERE (?1='' OR game=?1) AND (?2='' OR version=?2) AND (?3='' OR category=?3) ORDER BY created_at DESC LIMIT 100")
				.bind(game, version, category)
				.all();
	let content = "";
	for (const r of rows.results) {
		const id = r.signature ?? r.id;
		const details =
			crashes && q.get("id") === id && game === r.game
				? (
						await db.prepare("SELECT version,report,created_at FROM crash_reports WHERE game=? AND signature=? ORDER BY created_at DESC").bind(game, id).all()
					).results
						.map((row) => `<pre>${e(row.version)}\n${e(row.report)}</pre>`)
						.join("")
				: crashes
					? `<a href="?game=${encodeURIComponent(String(r.game))}&amp;id=${encodeURIComponent(String(id))}">View reports</a>`
					: `<pre>${e(r.details)}</pre>`;
		content += card(
			r.game + " · " + (crashes ? r.title : r.category),
			`<p>${crashes ? e(r.count) + " crashes" : e(r.text)}</p><details><summary>Details</summary>${table([Object.fromEntries(Object.entries(r).filter(([key]) => key !== "details" && key !== "text"))])}${details}` +
				form(section, hidden("game", r.game) + hidden("id", id), "Delete", true) +
				"</details>",
		);
	}
	return filter + (content || card("Inbox", "No reports match these filters."));
}

export async function admin(env: Env, section: string, q: URLSearchParams, f?: Fields) {
	switch (section) {
		case "games":
		case "settings":
			if (f) {
				check((section === "games") === Boolean(f.game));
				await configure(env, f);
				return "";
			}
			return section === "settings"
				? serviceEditor(env)
				: Object.entries(env.GAMES)
						.map(([id, g]) => `<details><summary>${e(g.name || id)} · ${e(id)}</summary>${gameEditor(id, g)}</details>`)
						.join("") + card("New game", gameEditor("", {}));
		case "integrations":
			return integrations(env, f);
		case "live_config":
			return live(env, f);
		case "moderation":
			return moderation(env, q, f);
		case "leaderboards":
			return boards(env, q, f);
		case "crashes":
		case "feedback":
			return inbox(env, section, q, f);
		default:
			check(false);
	}
}
