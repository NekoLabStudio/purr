// One ephemeral ECDH key per snapshot. The owner keeps the private recovery key offline.
// Each object is authenticated separately, bound to its snapshot and position. The last
// upload is the encrypted inventory, so an interrupted snapshot cannot be mistaken for a full one.
import { base64url, fromBase64url, randomToken, sha256Hex } from "../crypto";

const encoder = new TextEncoder();
const curve = { name: "ECDH", namedCurve: "P-256" };
export const format = "purr-backup-1";
export interface Recipient {
	publicKey: string;
	salt: string;
	fingerprint: string;
}
export interface Recovery extends Recipient {
	format: string;
	privateKey: string;
}
export interface Inventory {
	version: string;
	created: number;
	objects: { key: string; metadata: Record<string, string>; uploaded: number }[];
}
export interface Header {
	format: string;
	id: string;
	ephemeral: string;
	fingerprint: string;
	inventory: string;
}

async function pair() {
	const keys = (await crypto.subtle.generateKey(curve, true, ["deriveBits"])) as CryptoKeyPair;
	const publicKey = base64url((await crypto.subtle.exportKey("raw", keys.publicKey)) as ArrayBuffer);
	return { publicKey, privateKey: keys.privateKey };
}

export async function generateRecovery() {
	const { publicKey, privateKey } = await pair();
	// The extra shared salt also authenticates the source against a bucket operator who
	// knows the public key. The service stores it encrypted with the portal key.
	const recipient: Recipient = { publicKey, salt: randomToken(), fingerprint: (await sha256Hex(publicKey)).slice(0, 16) };
	const recovery: Recovery = { ...recipient, format, privateKey: base64url((await crypto.subtle.exportKey("pkcs8", privateKey)) as ArrayBuffer) };
	return { recipient, recovery };
}

async function derive(privateKey: CryptoKey, peer: string, salt: string, id: string) {
	const publicKey = await crypto.subtle.importKey("raw", fromBase64url(peer), curve, false, []);
	const algorithm = { name: "ECDH", public: publicKey };
	const bits = await crypto.subtle.deriveBits(algorithm, privateKey, 256);
	const material = await crypto.subtle.importKey("raw", bits, "HKDF", false, ["deriveKey"]);
	return crypto.subtle.deriveKey(
		{ name: "HKDF", hash: "SHA-256", salt: fromBase64url(salt), info: encoder.encode(format + "/" + id) },
		material,
		{ name: "AES-GCM", length: 256 },
		false,
		["encrypt", "decrypt"],
	);
}

function parameters(id: string, index: number) {
	const iv = new Uint8Array(12);
	new DataView(iv.buffer).setBigUint64(4, BigInt(index));
	return { name: "AES-GCM", iv, additionalData: encoder.encode(format + "/" + id + "/" + index) };
}

export async function writer(recipient: Recipient, id: string) {
	const { privateKey, publicKey } = await pair();
	const key = await derive(privateKey, recipient.publicKey, recipient.salt, id);
	const encrypt = (index: number, data: ArrayBuffer) => crypto.subtle.encrypt(parameters(id, index), key, data);
	return {
		encrypt,
		async manifest(inventory: Inventory) {
			const ciphertext = await encrypt(0, bytes(inventory));
			const header: Header = { format, id, ephemeral: publicKey, fingerprint: recipient.fingerprint, inventory: base64url(ciphertext) };
			return bytes(header);
		},
	};
}

export function bytes(value: unknown) {
	return new Uint8Array(encoder.encode(JSON.stringify(value))).buffer;
}

export async function reader(recovery: Recovery, header: Header) {
	if (header.format !== format || recovery.format !== format || recovery.fingerprint !== header.fingerprint)
		throw new Error("Wrong recovery key or backup format.");
	const privateKey = await crypto.subtle.importKey("pkcs8", fromBase64url(recovery.privateKey), curve, false, ["deriveBits"]);
	const key = await derive(privateKey, header.ephemeral, recovery.salt, header.id);
	const decrypt = (index: number, data: ArrayBuffer) => crypto.subtle.decrypt(parameters(header.id, index), key, data);
	const inventory: Inventory = JSON.parse(new TextDecoder().decode(await decrypt(0, fromBase64url(header.inventory).buffer)));
	return { inventory, decrypt };
}
