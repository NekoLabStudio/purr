// Exercise the packaged executable from an empty directory. A software authenticator signs
// a real WebAuthn challenge with a fresh P-256 key, without a browser or a user's keychain.
import assert from "node:assert/strict";
import { createServer } from "node:http";
import { spawn, spawnSync } from "node:child_process";
import { createHash, generateKeyPairSync, randomBytes, sign } from "node:crypto";
import { mkdtempSync, rmSync, writeFileSync, readFileSync, mkdirSync, existsSync } from "node:fs";
import { tmpdir } from "node:os";
import { resolve, join } from "node:path";
import { once } from "node:events";
import { test } from "node:test";
import { isoCBOR } from "@simplewebauthn/server/helpers";

const encode = (value) => Buffer.from(value).toString("base64url");
const hash = (data) => createHash("sha256").update(data).digest();

test("standalone staff passkeys, encrypted S3 recovery, player saves and Worker import plan", { timeout: 30000 }, async (t) => {
	const dir = mkdtempSync(join(tmpdir(), "purr-online-"));
	const email = "owner@example.org";
	let server,
		origin,
		log = "",
		cookie = "";
	async function stop() {
		if (server.exitCode === null && !server.signalCode) {
			server.kill();
			await once(server, "exit");
		}
	}
	t.after(async () => {
		await stop();
		rmSync(dir, { recursive: true, force: true });
	});
	async function start(data = "purr-data") {
		server = spawn(resolve("dist/purr-online"), [], {
			cwd: dir,
			env: { PURR_DATA: data, ADMIN_EMAIL: email, PORT: "0", EMAIL_DRIVER: "log", PATH: process.env.PATH },
			stdio: ["ignore", "pipe", "inherit"],
		});
		log = "";
		server.stdout.on("data", (chunk) => (log += chunk));
		await Promise.race([
			once(server.stdout, "data"),
			once(server, "exit").then(() => {
				throw Error("Server exited");
			}),
		]);
		origin = "http://localhost:" + /:(\d+)\//.exec(log)[1];
	}
	async function send(path, fields) {
		const body = fields && (fields instanceof FormData ? fields : new URLSearchParams(fields));
		const res = await fetch(origin + path, { method: body ? "POST" : "GET", headers: { origin, cookie }, body, redirect: "manual" });
		assert.ok(res.status < 400, path + " " + res.status + " " + (res.status >= 400 ? (await res.text()).slice(-250) : ""));
		if (res.headers.has("set-cookie")) cookie = res.headers.get("set-cookie").split(";")[0];
		return res;
	}
	await start();
	const invite = await (await send("/portal/invite", { email })).text();
	for (let i = 0; i < 100 && !log.includes("is your staff"); i++) await new Promise(resolve => setTimeout(resolve, 20));
	const challenge = /name="challenge" value="([^"]+)"/.exec(invite)[1],
		code = /: (\d{6}) is your staff/.exec(log)[1];
	const page = await (await send("/portal/enrol", { email, challenge, code })).text();
	const key = async (fields) => (await send("/portal/key", fields)).json();
	const reg = await key({ kind: "register", ticket: /data-ticket="([^"]+)"/.exec(page)[1] });
	const { privateKey, publicKey } = generateKeyPairSync("ec", { namedCurve: "prime256v1" });
	const { x, y } = publicKey.export({ format: "jwk" });
	const cose = isoCBOR.encode(
		new Map([
			[1, 2],
			[3, -7],
			[-1, 1],
			[-2, Buffer.from(x, "base64url")],
			[-3, Buffer.from(y, "base64url")],
		]),
	);
	const raw = randomBytes(32),
		id = encode(raw);
	const client = (type, options) => Buffer.from(JSON.stringify({ type, challenge: options.challenge, origin, crossOrigin: false }));
	const data = Buffer.concat([hash("localhost"), Buffer.from([69, 0, 0, 0, 0]), Buffer.alloc(16), Buffer.from([0, 32]), raw, cose]);
	const attestationObject = encode(
		isoCBOR.encode(
			new Map([
				["fmt", "none"],
				["attStmt", new Map()],
				["authData", data],
			]),
		),
	);
	const response = (fields) => JSON.stringify({ id, rawId: id, type: "public-key", clientExtensionResults: {}, response: fields });
	await key({
		kind: "register",
		ticket: reg.id,
		response: response({ attestationObject, clientDataJSON: encode(client("webauthn.create", reg.options)) }),
	});
	assert.equal(cookie, "");
	async function staffLogin(counter, kind = "login") {
		const auth = await key({ kind });
		const authData = Buffer.concat([hash("localhost"), Buffer.from([5, 0, 0, 0, counter])]);
		const clientData = client("webauthn.get", auth.options);
		const signature = encode(sign("sha256", Buffer.concat([authData, hash(clientData)]), privateKey));
		const result = await key({
			kind,
			ticket: auth.id,
			response: response({ signature, authenticatorData: encode(authData), clientDataJSON: encode(clientData) }),
		});
		assert.ok(cookie);
		return result.approval;
	}
	await staffLogin(1);
	await send("/portal/games", { game: "demo", name: "Demo" });
	await send("/portal/live_config", { game: "demo", key: "season", value: "2" });
	const brand = new FormData();
	for (const [k, v] of Object.entries({ name: "Studio", welcome: "Welcome", accent: "#123456", paper: "#ffffff", ink: "#333333" })) brand.set(k, v);
	const png = Buffer.from("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jRZkAAAAASUVORK5CYII=", "base64");
	brand.set("logo", new Blob([png], { type: "image/png" }), "studio.png");
	await send("/portal/branding", brand);
	const api = async (path, value) =>
		(await fetch(origin + path, { method: "POST", body: JSON.stringify(value), headers: { "content-type": "application/json" } })).json();
	const player = { game: "demo", email: "player@example.org" };
	const started = await api("/auth/email/start", player);
	const verified = await api("/auth/email/verify", { ...player, challenge: started.challenge, code: /player@example.org: (\d{6})/.exec(log)[1] });
	assert.ok(verified.token);
	const authHeaders = { authorization: "Bearer " + verified.token };
	const saved = await fetch(origin + "/saves/demo/slot", {
		method: "PUT",
		headers: { ...authHeaders, "x-save-version": "0", "x-save-summary": '{"level":8}' },
		body: "saved bytes",
	});
	assert.equal(saved.status, 200);
	const destination = join(dir, "snapshot");
	mkdirSync(destination);
	const s3 = createServer(async (req, res) => {
		const file = req.url.split("/").at(-1);
		assert.match(file, /^(?:[0-9]+\.bin|manifest\.json)$/);
		assert.match(req.headers.authorization, /AWS4-HMAC-SHA256/);
		const chunks = [];
		for await (const chunk of req) chunks.push(chunk);
		writeFileSync(join(destination, file), Buffer.concat(chunks));
		res.end();
	});
	s3.listen(0, "127.0.0.1");
	await once(s3, "listening");
	t.after(() => s3.close());
	const approval = await staffLogin(2, "confirm-backups");
	assert.ok(approval);
	const recovery = await (await send("/portal/backups", { action: "key", approval })).json();
	const recoveryPath = join(dir, "recovery.json");
	writeFileSync(recoveryPath, JSON.stringify(recovery));
	await send("/portal/backups", {
		action: "save",
		fingerprint: recovery.fingerprint,
		endpoint: "http://127.0.0.1:" + s3.address().port,
		bucket: "purr-backups",
		region: "auto",
		accessKeyId: "key",
		secretAccessKey: "secret",
		cadence: "daily",
		hour: "3",
		day: "Monday",
		interval: "6",
	});
	await send("/portal/backups", { action: "run" });
	await stop();
	const restore = (name) =>
		spawnSync(resolve("dist/purr-online"), ["restore", destination, recoveryPath, join(dir, name)], { cwd: dir, encoding: "utf8" });
	const restored = restore("restored");
	assert.equal(restored.status, 0, restored.stderr);
	assert.notEqual(restore("restored").status, 0);
	const settings = (folder) => JSON.parse(readFileSync(join(dir, folder, "instance.json")));
	for (const k of ["SESSION_SECRET", "IDENTITY_SECRET", "PORTAL_SECRET", "ADMIN_EMAIL"]) assert.equal(settings("restored")[k], settings("purr-data")[k]);
	const plan = spawnSync("bun", ["standalone/restore-worker.ts", join(dir, "restored")], { encoding: "utf8" });
	assert.equal(plan.status, 0, plan.stderr);
	assert.match(plan.stdout, /Dry run/);
	writeFileSync(join(destination, "2.bin"), "corrupt");
	assert.notEqual(restore("damaged").status, 0);
	assert.ok(!existsSync(join(dir, "damaged")));
	await start("restored");
	cookie = "";
	await staffLogin(3);
	assert.match(await (await send("/portal/backups")).text(), /purr-backups/);
	await send("/portal/logout", {});
	const account = await fetch(origin + "/account", { headers: authHeaders });
	assert.equal((await account.json()).id, verified.account_id);
	const save = await fetch(origin + "/saves/demo/slot", { headers: authHeaders });
	assert.equal(save.headers.get("x-save-version"), "1");
	assert.equal(save.headers.get("x-save-summary"), '{"level":8}');
	assert.equal(await save.text(), "saved bytes");
	assert.match(await (await send("/")).text(), /Studio/);
	assert.deepEqual(Buffer.from(await (await send("/portal/logo")).arrayBuffer()), png);
	assert.equal((await (await send("/live-config/demo")).json()).values[0].value, 2);
});
