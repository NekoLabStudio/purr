import { passkeyScript } from "./browser";
import type { Env } from "../env";
import { check } from "./validation";
import { logo, font } from "./assets";

export const e = (value: unknown) =>
	String(value ?? "")
		.replaceAll("&", "&amp;")
		.replaceAll("<", "&lt;")
		.replaceAll(">", "&gt;")
		.replaceAll('"', "&quot;")
		.replaceAll("'", "&#39;");
export const label = (key: string) =>
	key
		.replaceAll("_", " ")
		.toLowerCase()
		.replace(/^./, (c) => c.toUpperCase());
export const input = (key: string, value: unknown = "", type = "text", title = label(key), attrs = "") =>
	`<label>${e(title)}<input type="${type}" name="${key}" value="${e(value)}" ${attrs}></label>`;
export const hidden = (key: string, value: unknown) => `<input type="hidden" name="${key}" value="${e(value)}">`;
export const select = (key: string, values: string[], current: unknown = "", title = label(key)) =>
	`<label>${e(title)}<select name="${key}">${values.map((v) => `<option value="${e(v)}" ${String(current) === v ? "selected" : ""}>${v ? e(label(v)) : "Default"}</option>`).join("")}</select></label>`;
export const area = (key: string, value: unknown, title = label(key)) =>
	`<label>${e(title)}<textarea rows="4" name="${key}">${e(value)}</textarea></label>`;
export const form = (action: string, body: string, button: string, danger = false) =>
	`<form method="post" action="/portal/${action}" ${action === "branding" ? 'enctype="multipart/form-data"' : ""}>${body}<button ${danger ? 'class="danger"' : ""}>${e(button)}</button></form>`;
export const card = (title: string, body: string) => `<section><h2>${e(title)}</h2>${body}</section>`;
export const date = (n: number) => new Date(n * 1000).toISOString().slice(0, 16).replace("T", " ") + " UTC";
export function table(rows: Record<string, unknown>[]) {
	if (!rows.length) return "<p>Nothing here yet.</p>";
	return `<div class="scroll"><table><thead><tr>${Object.keys(rows[0])
		.map((k) => `<th>${e(label(k))}</th>`)
		.join("")}</tr></thead><tbody>${rows
		.map(
			(r) =>
				`<tr>${Object.entries(r)
					.map(([k, v]) => `<td>${e(typeof v === "number" && v && (k.endsWith("_at") || k === "at" || k === "banned_until") ? date(v) : v)}</td>`)
					.join("")}</tr>`,
		)
		.join("")}</tbody></table></div>`;
}

export const defaults = { name: "Purr", accent: "#e9d155", paper: "#f5f1e6", ink: "#1c1b22", welcome: "Manage your player account" };
export type Brand = typeof defaults;
export async function brand(env: Env): Promise<Brand> {
	const data = await env.DB.prepare("SELECT value FROM portal_settings WHERE name='brand'").first<string>("value");
	return data ? JSON.parse(data) : defaults;
}
const logoKey = "portal/logo";
export async function asset(env: Env, name: string) {
	if (name === "font")
		return new Response(
			Uint8Array.from(atob(font), (c) => c.charCodeAt(0)),
			{ headers: { "content-type": "font/woff2", "cache-control": "public,max-age=86400" } },
		);
	const file = await env.SAVES.get(logoKey);
	return new Response(file?.body ?? logo, {
		headers: {
			"content-type": file?.customMetadata?.type ?? "image/svg+xml",
			"cache-control": "no-store",
			"x-content-type-options": "nosniff",
			"content-security-policy": "default-src 'none'; sandbox",
		},
	});
}
function luminance(hex: string) {
	const [r, g, b] = [1, 3, 5].map((i) => {
		const n = parseInt(hex.slice(i, i + 2), 16) / 255;
		return n <= 0.04045 ? n / 12.92 : ((n + 0.055) / 1.055) ** 2.4;
	});
	return r * 0.2126 + g * 0.7152 + b * 0.0722;
}

export async function saveBrand(env: Env, fields: Record<string, string>, file: File | null) {
	if (fields.reset) {
		await env.SAVES.delete(logoKey);
		await env.DB.prepare("DELETE FROM portal_settings WHERE name='brand'").run();
		return;
	}
	const { name, welcome, accent, paper, ink } = fields;
	check(name && name.length <= 60 && welcome?.length <= 120 && [accent, paper, ink].every((c) => /^#[a-f0-9]{6}$/i.test(c)));
	const light = Math.max(luminance(paper), luminance(ink));
	const dark = Math.min(luminance(paper), luminance(ink));
	check((light + 0.05) / (dark + 0.05) >= 4.5, "Choose more contrast between paper and ink so everyone can read the page.");
	if (file?.size) {
		check(file.size <= 512 * 1024, "Choose a logo up to 512 KB.");
		const data = await file.arrayBuffer();
		const head = new Uint8Array(data);
		const type = [137, 80, 78, 71, 13, 10, 26, 10].every((b, i) => head[i] === b)
			? "image/png"
			: head[0] === 255 && head[1] === 216 && head[2] === 255
				? "image/jpeg"
				: String.fromCharCode(...head.slice(0, 12)).match(/^RIFF....WEBP$/s)
					? "image/webp"
					: "";
		check(type, "Choose a PNG, JPEG or WebP logo.");
		await env.SAVES.put(logoKey, data, { customMetadata: { type } });
	} else if (fields.clear) await env.SAVES.delete(logoKey);
	await env.DB.prepare("INSERT OR REPLACE INTO portal_settings VALUES ('brand',?)").bind(JSON.stringify({ name, welcome, accent, paper, ink })).run();
}
export function branding(b: Brand) {
	return card(
		"Identity",
		form(
			"branding",
			`<div class="row"><img class="logo" id="preview" src="/portal/logo" alt="Current logo">
	<label>Logo · PNG, JPEG or WebP up to 512 KB<input type="file" name="logo" accept="image/png,image/jpeg,image/webp"></label></div>
	<label><input type="checkbox" name="clear"> Use the Purr logo</label>` +
				input("name", b.name, "text", "Site name", "required maxlength=60") +
				input("welcome", b.welcome, "text", "Sign-in heading", "maxlength=120") +
				`<div class="grid">${input("accent", b.accent, "color")}${input("paper", b.paper, "color")}${input("ink", b.ink, "color")}</div>`,
			"Save appearance",
		) + form("branding", hidden("reset", "1"), "Restore Purr defaults", true),
	);
}

export function page(b: Brand, title: string, content: string, sections: string[] = [], status = 200) {
	const nonce = crypto.randomUUID();
	const nav = sections.map((s) => `<a ${s === title ? 'aria-current="page"' : ""} href="/portal/${s}">${e(label(s))}</a>`).join("");
	const dark = b.paper === defaults.paper && b.ink === defaults.ink;
	return new Response(
		`<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
	<title>${e(label(title))} · ${e(b.name)}</title><link rel="icon" href="/portal/logo"><style nonce="${nonce}">
	@font-face{font-family:Bricolage;src:url(/portal/font);font-weight:200 800;font-display:swap}
	:root{--paper:${b.paper};--ink:${b.ink};--accent:${b.accent};--on-accent:${luminance(b.accent) < 0.18 ? "#fff" : "#101014"};--card:${dark ? "#fcfaf4" : "var(--paper)"};--dots:${dark ? "#e0d9c7" : "color-mix(in srgb,var(--ink) 12%,var(--paper))"};--line:color-mix(in srgb,var(--ink) 18%,transparent)}
	${dark ? "@media(prefers-color-scheme:dark){:root{color-scheme:dark;--paper:#17161b;--card:#201f26;--ink:#f3f2ee;--dots:#2a2930}}" : ""}
	*{box-sizing:border-box}body{margin:0;background:radial-gradient(var(--dots) 1px,transparent 1.3px) 0 0/18px 18px,var(--paper);color:var(--ink);font:16px/1.55 system-ui;overflow-wrap:anywhere}
	main{width:min(1040px,92%);margin:3rem auto 6rem}main.small{max-width:460px;margin-top:12vh}
	header,.row,nav{display:flex;gap:1rem;align-items:center;flex-wrap:wrap}header{justify-content:space-between;margin-bottom:1.5rem}
	h1,h2,strong,button,summary,nav,a{font-family:Bricolage,system-ui;font-weight:720;line-height:1.15;letter-spacing:-.025em}
	h1,strong{font-size:clamp(2rem,5vw,2.8rem)}h2{font-size:1.5rem;margin:0 0 1rem}
	.logo{height:64px;max-width:180px;object-fit:contain}nav{gap:.25rem}a{color:inherit}
	nav a{padding:.65rem .8rem;text-decoration:none;border-radius:10px}nav a:hover,[aria-current]{background:var(--accent);color:var(--on-accent)}
	section,details{background:var(--card);padding:clamp(1rem,4vw,2rem);border:1px solid var(--line);border-radius:20px;margin:1rem 0;box-shadow:0 3px var(--line)}
	summary{cursor:pointer;font-size:1.15rem}form{display:grid;gap:1rem}form+form,details form{margin-top:1rem}label{font-size:.9rem;font-weight:600;min-width:0}
	input:not([type=checkbox]),select,textarea{width:100%;margin-top:.35rem;display:block;padding:.7rem;background:var(--paper);color:inherit;font:inherit;font-weight:400;border:1px solid var(--line);border-radius:9px}
	input[type=color]{height:4rem}textarea,pre{font-family:ui-monospace,monospace;white-space:pre-wrap;overflow-wrap:anywhere}
	button{background:var(--accent);color:var(--on-accent);border:1px solid #1c1b2230;border-radius:10px;padding:.8rem 1.2rem;cursor:pointer;font-size:1rem}
	button:hover{filter:brightness(.93)}button.danger{background:#9c3227;color:white}header button{background:var(--card);color:inherit;border-color:var(--line)}
	.grid{display:grid;gap:1rem;grid-template-columns:repeat(auto-fit,minmax(min(210px,100%),1fr))}.scroll{overflow:auto}table{border-collapse:collapse;width:100%;font-size:.9rem}
	th,td{text-align:left;border-bottom:1px solid var(--line);padding:.6rem;min-width:6rem;max-width:26rem}th{white-space:nowrap}
	</style><main class="${nav ? "" : "small"}"><header><div class="row"><img class="logo" alt="" src="/portal/logo"><strong>${e(b.name)}</strong></div>
	${nav ? form("logout", "", "Sign out") : ""}</header><nav>${nav}</nav><h1>${e(title === "sign_in" ? b.welcome : label(title))}</h1>${content}</main>
	<script nonce="${nonce}">${passkeyScript}document.querySelector('input[name=logo]')?.addEventListener('change',event=>{const file=event.target.files[0];if(file&&file.size<=524288)document.querySelector('#preview').src=URL.createObjectURL(file)})</script></html>`,
		{
			status,
			headers: {
				"content-type": "text/html;charset=utf-8",
				"cache-control": "no-store",
				"referrer-policy": "same-origin",
				"x-content-type-options": "nosniff",
				"content-security-policy": `default-src 'none'; connect-src 'self'; img-src 'self' blob:; font-src 'self'; script-src 'nonce-${nonce}'; style-src 'nonce-${nonce}'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'`,
			},
		},
	);
}
