// Move an offline recovery to an empty, migrated D1 database and a new R2 bucket.
// Only the explicit --apply <worker> mode contacts Cloudflare.
import { Database } from "bun:sqlite";
import { AwsClient } from "aws4fetch";
import { applyEdits, modify, parse } from "jsonc-parser";
import { appendFileSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { spawnSync } from "node:child_process";
import { secrets, tables } from "../src/backups/snapshot";

function wrangler(...args: string[]) {
	const result = spawnSync("npx", ["wrangler", ...args], { encoding: "utf8", env: { ...process.env, CI: "1" } });
	if (result.status !== 0) throw new Error("Wrangler failed during " + args[0] + ". Check the fresh target before continuing.");
	return result.stdout;
}
function sqlValue(value: unknown) {
	if (value === null) return "NULL";
	if (typeof value === "number" && Number.isFinite(value)) return String(value);
	if (typeof value === "string") return "CAST(X'" + Buffer.from(value, "utf8").toString("hex") + "' AS TEXT)";
	throw new Error("Unsupported data type.");
}

async function main() {
	const [source, flag, name] = process.argv.slice(2);
	const text = readFileSync("wrangler.jsonc", "utf8");
	const config = parse(text);
	const database = config.d1_databases.find((v: { binding: string }) => v.binding === "DB").database_name;
	const bucket = config.r2_buckets.find((v: { binding: string }) => v.binding === "SAVES").bucket_name;
	if (!source || (flag && (flag !== "--apply" || !name || name !== config.name)))
		throw new Error("Usage: bun standalone/restore-worker.ts RESTORED_DIRECTORY [--apply NEW_WORKER_NAME]");
	const db = new Database(join(source, "online.sqlite"), { readonly: true });
	const values = JSON.parse(readFileSync(join(source, "instance.json"), "utf8"));
	const secretValues: Record<string, string> = {};
	for (const key of secrets) {
		if (values[key] !== undefined) secretValues[key] = values[key];
		delete values[key];
	}
	if (!secretValues.SESSION_SECRET || !secretValues.IDENTITY_SECRET || !values.GAMES) throw new Error("Incomplete recovery.");
	const configText = applyEdits(text, modify(text, ["vars"], values, { formattingOptions: { insertSpaces: false, tabSize: 1 } }));
	const scratch = mkdtempSync(join(tmpdir(), "purr-import-"));
	try {
		const sql = join(scratch, "restore.sql"),
			keys = join(scratch, "secrets.json");
		writeFileSync(keys, JSON.stringify(secretValues), { mode: 0o600 });
		const names = [...tables, "backup_target"];
		let rows = 0;
		for (const table of names) {
			for (const row of db.query("SELECT * FROM " + table).iterate() as Iterable<Record<string, unknown>>) {
				const columns = Object.keys(row);
				if (columns.some((c) => !/^[a-z_0-9]+$/.test(c))) throw new Error("Unexpected column.");
				appendFileSync(
					sql,
					`INSERT INTO ${table} (${columns.map((k) => '"' + k + '"').join(",")}) VALUES (${Object.values(row).map(sqlValue).join(",")});\n`,
					{ mode: 0o600 },
				);
				rows++;
			}
		}
		const objects = db.query("SELECT key FROM objects").all() as { key: string }[];
		console.log("Recovered", rows, "rows and", objects.length, "objects. Target:", config.name, database, bucket);
		if (!flag) {
			console.log("Dry run. No changes made.");
			return;
		}
		const { R2_ACCOUNT_ID: account, R2_ACCESS_KEY_ID: accessKeyId, R2_SECRET_ACCESS_KEY: secretAccessKey } = process.env;
		if (!account || !/^[0-9a-f]{32}$/.test(account) || !accessKeyId || !secretAccessKey || !/^[a-z0-9-]+$/.test(bucket))
			throw new Error("Set R2_ACCOUNT_ID, R2_ACCESS_KEY_ID and R2_SECRET_ACCESS_KEY for the new bucket.");
		const client = new AwsClient({ accessKeyId, secretAccessKey, region: "auto", service: "s3" });
		const base = `https://${account}.r2.cloudflarestorage.com/${bucket}`;
		const list = await client.fetch(base + "?list-type=2&max-keys=1", { redirect: "manual" });
		if (!list.ok || !/<KeyCount>0<\/KeyCount>/.test(await list.text())) throw new Error("The R2 bucket must be empty.");
		const query = names.map((t) => "SELECT 1 FROM " + t).join(" UNION ALL ") + " LIMIT 1";
		const result = JSON.parse(wrangler("d1", "execute", database, "--remote", "--json", "--command", query));
		if (result[0]?.results?.length !== 0) throw new Error("The D1 database must be empty.");
		for (const { key } of objects) {
			const { data, metadata } = db.query("SELECT data,metadata FROM objects WHERE key=?").get(key) as { data: Uint8Array; metadata: string };
			const headers = new Headers({ "if-none-match": "*" });
			for (const [k, v] of Object.entries(JSON.parse(metadata))) headers.set("x-amz-meta-" + k, String(v));
			const response = await client.fetch(base + "/" + key.split("/").map(encodeURIComponent).join("/"), {
				method: "PUT",
				headers,
				body: new Uint8Array(data),
				redirect: "manual",
			});
			if (!response.ok) throw new Error("R2 upload failed.");
		}
		wrangler("d1", "execute", database, "--remote", "--yes", "--file", sql);
		writeFileSync("wrangler.jsonc", configText);
		wrangler("deploy", "--secrets-file", keys);
		console.log("Restored the Worker.");
	} finally {
		db.close();
		rmSync(scratch, { recursive: true, force: true });
	}
}
await main();
