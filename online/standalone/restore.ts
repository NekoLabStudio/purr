import { existsSync, mkdtempSync, renameSync, rmSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { reader } from "../src/backups/format";
import { tables, type Snapshot } from "../src/backups/snapshot";
import { storage } from "./storage";

// Recovery is offline. Only publish a new directory once every encrypted part has been
// authenticated, every migration has run and SQLite has accepted the foreign keys.
export async function restore(args: string[], migrations: Record<string, string>) {
	if (args.length !== 3) throw new Error("Usage: purr-online restore SNAPSHOT_DIRECTORY RECOVERY_FILE NEW_DIRECTORY");
	const [source, key, destination] = args.map((path) => resolve(path));
	if (existsSync(destination)) throw new Error("Choose a new directory. Restore never replaces existing data.");
	const file = (name: string) => Bun.file(join(source, name));
	const { inventory, decrypt } = await reader(await Bun.file(key).json(), await file("manifest.json").json());
	const part = async (index: number) => decrypt(index, await file(index + ".bin").arrayBuffer());
	const { bindings, rows, target }: Snapshot = JSON.parse(new TextDecoder().decode(await part(1)));
	if (!bindings.SESSION_SECRET || !bindings.IDENTITY_SECRET || !bindings.GAMES) throw new Error("Missing service bindings.");
	const temp = mkdtempSync(join(dirname(destination), ".purr-restore-"));
	try {
		const { DB, SAVES, close } = storage(join(temp, "online.sqlite"), migrations);
		try {
			for (const table of tables) {
				const records = rows[table];
				if (!Array.isArray(records)) throw new Error("Missing database table.");
				for (let i = 0; i < records.length; i += 500) {
					await DB.batch(
						records.slice(i, i + 500).map((row) => {
							const columns = Object.keys(row);
							if (!columns.every((name) => /^[a-z_][a-z_0-9]*$/.test(name))) throw new Error("Bad column.");
							return DB.prepare(`INSERT INTO ${table} (${columns.map((c) => '"' + c + '"').join(",")}) VALUES (${columns.map(() => "?").join(",")})`).bind(
								...Object.values(row),
							);
						}),
					);
				}
			}
			await DB.prepare("INSERT INTO backup_target(id,recipient,config) VALUES(1,?,?)").bind(target.recipient, target.config).run();
			for (const [index, object] of inventory.objects.entries()) {
				const data = await part(index + 2);
				await SAVES.put(object.key, data, { customMetadata: object.metadata });
				await DB.prepare("UPDATE objects SET uploaded=? WHERE key=?").bind(object.uploaded, object.key).run();
			}
		} finally {
			close();
		}
		writeFileSync(join(temp, "instance.json"), JSON.stringify(bindings, null, 2), { mode: 0o600, flag: "wx" });
		renameSync(temp, destination);
	} catch {
		rmSync(temp, { recursive: true, force: true });
		throw new Error("Restore failed. Check all snapshot parts and the service version.");
	}
	console.log("Restored", inventory.objects.length, "objects and the instance database. Keep the restored directory private.");
}
