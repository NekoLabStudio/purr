# Purr online services

The online services for games made with Purr: accounts without stored email addresses, passwords or platform IDs, cloud saves, progress across platforms by email, local players and crossplay lobbies. Cloudflare Workers are the default. You can also build a standalone executable with SQLite.

To set up your own instance, run this in an empty folder (it asks a few questions and deploys to your Cloudflare account):

```sh
curl -fsSL https://oss.nekolab.studio/purr/online/setup.sh | sh
```

Open the service address to manage a player account. For administration choose **Staff sign-in**, verify the first administrator address given during setup and register a passkey. From there, manage games, integrations, moderation, leaderboards, crash reports, feedback, live config, branding and team access.

For standalone hosting, install Node.js 22 or later and Bun, then run `npm ci`, `npm run build:binary` and `./dist/purr-online`. The first run creates a private `purr-data` directory. See [standalone setup](https://oss.nekolab.studio/purr/online/getting-started/#standalone-server) for public HTTPS, email and backups. `npm run test:binary` builds and tests a temporary instance. To use the administration scripts with SQLite, set `PURR_DATA` to its directory and pass `--local`.

In **Backups**, the owner downloads the recovery key once and administrators can set up scheduled, encrypted S3 snapshots. See [backup and restore](https://oss.nekolab.studio/purr/online/backups/) for recovery on either host.

For Workers, `npm run configure` changes the deployment defaults, and `npm run update` brings in Purr's newest release. The settings, protocol and privacy notice are in [the documentation](https://oss.nekolab.studio/purr/online/) (`docs/online/` in this repository).

```sh
npm install
npm test              # the tests (the service in the Workers runtime, and the scripts)
npx wrangler dev      # a local copy, at http://localhost:8787
```

For a local copy, put `IDENTITY_SECRET`, `SESSION_SECRET` `ADMIN_EMAIL` and `EMAIL_DRIVER=log` in `.dev.vars` (which git ignores) and apply the database migrations first with `npx wrangler d1 migrations apply purr-online --local`. Codes then appear in `wrangler dev`'s output instead of being emailed.
