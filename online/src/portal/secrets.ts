import type { Env } from "../env";
import { base64url, fromBase64url, hmacBase64url } from "../crypto";

async function encryptionKey(env: Env, scope: string) {
	const raw = fromBase64url(await hmacBase64url(env.PORTAL_SECRET ?? env.SESSION_SECRET, "portal/" + scope + "/v1"));
	return crypto.subtle.importKey("raw", raw, "AES-GCM", false, ["encrypt", "decrypt"]);
}

export async function seal(env: Env, scope: string, data: unknown) {
	const iv = crypto.getRandomValues(new Uint8Array(12));
	const cipher = await crypto.subtle.encrypt({ name: "AES-GCM", iv }, await encryptionKey(env, scope), new TextEncoder().encode(JSON.stringify(data)));
	return base64url(iv) + "." + base64url(cipher);
}

export async function unseal<T>(env: Env, scope: string, value: string): Promise<T> {
	const [nonce, body] = value.split(".");
	const bytes = await crypto.subtle.decrypt({ name: "AES-GCM", iv: fromBase64url(nonce) }, await encryptionKey(env, scope), fromBase64url(body));
	return JSON.parse(new TextDecoder().decode(bytes));
}
