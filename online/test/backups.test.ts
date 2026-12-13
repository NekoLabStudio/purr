import { expect, it, vi } from "vitest";
import { backups, latestSlot, runBackup } from "../src/backups";
import { reader, type Recovery } from "../src/backups/format";
import type { Destination } from "../src/backups/snapshot";
import worker from "../src/index";
import { testEnv, deviceAccount } from "./helpers";

const fields = {
	action: "save",
	endpoint: "https://storage.example.org",
	region: "auto",
	prefix: "test",
	bucket: "purr-test",
	accessKeyId: "backup-access",
	secretAccessKey: "private-s3-secret",
	cadence: "daily",
	hour: "3",
	day: "Sunday",
	interval: "7",
};
async function setup() {
	await testEnv.DB.prepare("DELETE FROM backup_target").run();
	const download = (await backups(testEnv, true, { action: "key" })) as Response;
	const recovery = JSON.parse(new TextDecoder().decode(await download.arrayBuffer())) as Recovery;
	await backups(testEnv, true, { ...fields, fingerprint: recovery.fingerprint });
	return recovery;
}

it("schedules by UTC including the previous week and month", () => {
	const t = Date.parse("2026-03-01T02:17:00Z") / 1000;
	const due = (cadence: string) => latestSlot({ ...fields, hour: 3, day: 0, interval: 7, cadence } as Destination, t);
	expect(due("daily")).toBe(Date.parse("2026-02-28T03:00:00Z") / 1000);
	expect(due("weekly")).toBe(Date.parse("2026-02-22T03:00:00Z") / 1000);
	expect(due("monthly")).toBe(Date.parse("2026-02-01T03:00:00Z") / 1000);
	expect(due("every_6_hours")).toBe(t - 5 * 3600 - 17 * 60);
	expect(due("manual")).toBeNull();
	expect(t - due("custom")!).toBeLessThan(7 * 3600);
});

it("backs up service secrets, account data and private objects once per slot, with authenticated encryption", async () => {
	const account = await deviceAccount();
	const recovery = await setup();
	const stored = JSON.stringify(await testEnv.DB.prepare("SELECT * FROM backup_target").all());
	expect(stored).not.toContain(recovery.privateKey);
	expect(stored).not.toContain(fields.secretAccessKey);
	expect(await backups(testEnv, true)).not.toContain(fields.secretAccessKey);
	await testEnv.SAVES.put("accounts/example/game/foo/current", "player bytes", { customMetadata: { version: "7" } });
	const files = new Map<string, ArrayBuffer>();
	const spy = vi.spyOn(globalThis, "fetch").mockImplementation(async (req) => {
		const request = req as Request;
		expect(request.headers.get("authorization")).toContain("AWS4-HMAC-SHA256");
		files.set(new URL(request.url).pathname.split("/").at(-1)!, await request.arrayBuffer());
		return new Response(null, { status: 200 });
	});
	try {
		const tick = () => worker.scheduled({ cron: "7 * * * *" } as ScheduledController, testEnv);
		await Promise.all([tick(), tick()]);
		await tick();
		expect(spy).toHaveBeenCalledTimes(3);
		expect([...files.keys()]).toEqual(["1.bin", "2.bin", "manifest.json"]);
		const text = (data: ArrayBuffer) => new TextDecoder().decode(data);
		const raw = [...files.values()].map(text).join("");
		for (const secret of [testEnv.SESSION_SECRET, testEnv.IDENTITY_SECRET, account.id, fields.secretAccessKey, "player bytes", "accounts/example"])
			expect(raw).not.toContain(secret);
		const header = JSON.parse(text(files.get("manifest.json")!));
		const { inventory, decrypt } = await reader(recovery, header);
		const db = JSON.parse(text(await decrypt(1, files.get("1.bin")!)));
		expect(db.bindings.IDENTITY_SECRET).toBe(testEnv.IDENTITY_SECRET);
		expect(db.bindings.SESSION_SECRET).toBe(testEnv.SESSION_SECRET);
		expect(db.rows.accounts[0].id).toBe(account.id);
		expect(inventory.objects[0].metadata.version).toBe("7");
		expect(text(await decrypt(2, files.get("2.bin")!))).toBe("player bytes");
		const damaged = files.get("1.bin")!;
		new Uint8Array(damaged)[0] ^= 1;
		await expect(decrypt(1, damaged)).rejects.toThrow();
		await expect(reader({ ...recovery, salt: recovery.publicKey }, header)).rejects.toThrow();
	} finally {
		spy.mockRestore();
	}
});

it("never marks a failed upload complete or discloses provider responses", async () => {
	await setup();
	const spy = vi.spyOn(globalThis, "fetch").mockResolvedValue(new Response("sensitive details", { status: 403 }));
	try {
		await expect(runBackup(testEnv)).rejects.toThrow("HTTP 403");
		expect(spy).toHaveBeenCalledTimes(1);
		const page = await backups(testEnv, true);
		expect(page).toContain("HTTP 403");
		expect(page).not.toContain("sensitive details");
		await expect(backups(testEnv, false, { action: "key", confirm: "ROTATE" })).rejects.toThrow();
	} finally {
		spy.mockRestore();
	}
});
