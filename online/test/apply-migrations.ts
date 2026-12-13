import { beforeEach } from "vitest";
import { applyD1Migrations } from "cloudflare:test";
import { env } from "cloudflare:workers";

await applyD1Migrations(env.DB, env.TEST_MIGRATIONS);

// Each test starts with a fresh rolling email allowance.
beforeEach(async () => {
	await env.DB.prepare("DELETE FROM email_events").run();
});
