import { Database, type SQLQueryBindings } from "bun:sqlite";

// Keep D1's positional parameters (including repeated ?1), RETURNING and atomic batches.
class Query {
	constructor(
		private db: Database,
		private sql: string,
		private args: SQLQueryBindings[] = [],
	) {}
	bind(...args: SQLQueryBindings[]) {
		return new Query(this.db, this.sql, args);
	}
	execute() {
		const results = this.db.query(this.sql).all(...this.args);
		const { changes } = this.db.query("SELECT changes() AS changes").get() as { changes: number };
		return { results, meta: { changes }, success: true };
	}
	async run() {
		return this.execute();
	}
	async all() {
		return this.execute();
	}
	async first(column?: string) {
		const row = this.execute().results[0] as Record<string, unknown> | undefined;
		return (column ? row?.[column] : row) ?? null;
	}
}

export function storage(path: string, migrations: Record<string, string>) {
	const db = new Database(path, { create: true });
	db.exec(`PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;
		CREATE TABLE IF NOT EXISTS migrations(name TEXT PRIMARY KEY);
		CREATE TABLE IF NOT EXISTS objects(key TEXT PRIMARY KEY, data BLOB, metadata TEXT, etag TEXT, uploaded INTEGER);`);
	db.transaction(() => {
		for (const name of Object.keys(migrations).sort()) {
			if (db.query("SELECT 1 FROM migrations WHERE name=?").get(name)) continue;
			db.exec(migrations[name]);
			db.query("INSERT INTO migrations VALUES (?)").run(name);
		}
	})();
	const DB = {
		prepare: (sql: string) => new Query(db, sql),
		batch: async (queries: Query[]) => db.transaction(() => queries.map((query) => query.execute()))(),
	};

	interface Entry {
		key: string;
		metadata: string;
		uploaded: number;
		etag: string;
		size: number;
	}
	function info(row: Entry) {
		return { key: row.key, etag: row.etag, size: row.size, uploaded: new Date(row.uploaded), customMetadata: JSON.parse(row.metadata) };
	}
	const SAVES = {
		async list({ prefix }: { prefix: string }) {
			const rows = db.query("SELECT key, metadata, uploaded, etag, length(data) AS size FROM objects WHERE key GLOB ? ORDER BY key").all(prefix + "*");
			return { objects: (rows as Entry[]).map(info), truncated: false };
		},
		async get(key: string) {
			const row = db.query("SELECT *, length(data) AS size FROM objects WHERE key=?").get(key) as (Entry & { data: Uint8Array }) | null;
			return row && { ...info(row), body: row.data, arrayBuffer: async () => row.data.slice().buffer };
		},
		async put(key: string, data: ArrayBuffer, options: R2PutOptions = {}) {
			const condition = options.onlyIf;
			const etag = crypto.randomUUID();
			const result = db
				.query(
					`INSERT INTO objects VALUES (?,?,?,?,?)
				ON CONFLICT(key) DO UPDATE SET data=excluded.data, metadata=excluded.metadata, etag=excluded.etag, uploaded=excluded.uploaded
				WHERE ? OR etag=?`,
				)
				.run(
					key,
					new Uint8Array(data),
					JSON.stringify(options.customMetadata ?? {}),
					etag,
					Date.now(),
					condition ? 0 : 1,
					condition && "etagMatches" in condition ? (condition.etagMatches ?? null) : null,
				);
			return result.changes ? { etag } : null;
		},
		async delete(keys: string | string[]) {
			for (const key of [keys].flat()) db.query("DELETE FROM objects WHERE key=?").run(key);
		},
	};
	return {
		close: () => db.close(),
		DB: DB as unknown as D1Database,
		SAVES: SAVES as unknown as R2Bucket,
		expire: () => db.query("DELETE FROM objects WHERE key GLOB 'discarded/*' AND uploaded < ?").run(Date.now() - 30 * 86400000),
	};
}
