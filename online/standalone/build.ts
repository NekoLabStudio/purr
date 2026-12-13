import { parse } from "jsonc-parser";
import { resolve } from "node:path";
import { mkdirSync } from "node:fs";

async function files(dir: string, pattern: string) {
	const entries: Record<string, string> = {};
	for await (const path of new Bun.Glob(pattern).scan(dir)) entries[path] = await Bun.file(dir + "/" + path).text();
	return entries;
}

const { vars, ratelimits } = parse(await Bun.file("wrangler.jsonc").text());
const embedded = {
	migrations: await files("migrations", "*.sql"),
	templates: await files("src/email-templates", "**/*.{txt,html}"),
	vars,
	ratelimits,
};
mkdirSync("dist", { recursive: true });
await Bun.build({
	entrypoints: ["standalone/server.ts"],
	compile: { outfile: "dist/purr-online" },
	define: { EMBEDDED: JSON.stringify(embedded) },
	plugins: [
		{
			name: "standalone",
			setup(build) {
				build.onResolve({ filter: /^cloudflare:workers$/ }, () => ({ path: resolve("standalone/objects.ts") }));
			},
		},
	],
});
