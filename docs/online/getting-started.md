# Getting started

## Cloudflare requirements

- A Cloudflare account. The Workers Free plan is enough to start.
- Node.js 22 or later, and git.
- A way to send email, for players who add their address: Cloudflare's Email Sending (Workers Paid) or an [SMTP2GO](https://www.smtp2go.com) account (see [Email](email.md)).

## Setting up an instance

You need a Cloudflare account, Node.js 22 or later and git. In an empty folder, run:

```sh
curl -fsSL https://oss.nekolab.studio/purr/online/setup.sh | sh
```

It downloads Purr's newest release, signs you in to Cloudflare and asks for the first administrator’s email address and how to send email. You can leave games and TURN for the website. Leave the administrator address blank to keep staff registration disabled. Then it creates the database and the saves bucket, fills in `wrangler.jsonc`, deploys, and generates and stores the secrets. Last, it makes the folder a git repository and offers to push it to a new private GitHub repository. It prints your instance's address, which your games connect to. Keep the identity secret it shows somewhere safe: without it, no player can be matched to their account again (see [Secrets](secrets.md#identity-secret)).

The folder is yours from then on. Add [your own email templates](email.md#templates) there, and change its settings with `npm run configure` (see [Settings](settings.md)). Running `npm run setup` again is safe, and `npm run setup -- --dry-run` prints what it would do.

If you'd rather not use the script, [Setting up by hand](manual-setup.md) has the same steps one by one.

## Account website

Open the address you give the game. Players sign in with a code sent to the email they linked in a game. They can see which platforms are connected, change their display name, check cloud saves and recent activity, forget guest devices and delete their account across the instance. The service can show the providers but has no raw platform IDs to display.

### Staff sign-in

1. Choose the final HTTPS hostname before registering passkeys. For local development, use `http://localhost:8787`.
2. Choose **Staff sign-in** and **First time here?**. Enter the address you gave setup. For an existing Worker, apply the new migrations and set the `ADMIN_EMAIL` secret with `npx wrangler secret put ADMIN_EMAIL` before first registration.
3. Verify the enrolment email, create a passkey in your browser, then sign in with it. The code only authorises the first registration for an invited address. Staff have their own accounts. A game token or a player sign-in cannot grant staff access.
4. Add a backup under **Passkeys**. Passkeys belong to the website’s hostname. Keep a second one available before changing devices.
5. Open **Games**, add a game ID and choose its settings. **Integrations** sets up email, platform credentials and TURN. **Settings** controls retention, limits, moderation rules and daily emails. See [Settings](settings.md) for the effect of each choice.

Under **Backups**, [schedule encrypted snapshots](backups.md) to a separate S3-compatible bucket. The initial owner downloads the recovery file once.

Under **Branding**, set the site name, heading and colours. Upload a PNG, JPEG or WebP logo up to 512 KB and check the preview before saving. Restore the Purr defaults at any time.

Confirm changes to staff access, passkeys, integrations and recovery keys with a registered passkey. Removing a passkey ends all your staff sessions. Use [Settings](settings.md#website-access) to turn off the player website or allow search indexing. Review the [email limits](email.md#delivery-limits) before launch.

Under **Team**, give a colleague a recognisable name, their email address and a role. Tell them to follow the same registration steps. You can change their role or revoke access here. Both end their current sessions. To replace a lost passkey when no backup is available, revoke that colleague and invite them again. The initial owner is protected from removal here. Recovery for that account requires the database operator to remove its row from `portal_staff` and enrol again using the configured address.

| Role | Access |
|---|---|
| Administrator | All sections, including team, settings and branding |
| Moderator | Player reports, bans, names, test players and leaderboards |
| Support | Feedback |
| Developer | Crash reports and feedback |
| Operator | Live configuration and scheduled values |

## Standalone server

Build on the target platform with Node.js 22 or later and Bun. From the online services folder, run

```sh
npm ci
npm run build:binary
./dist/purr-online
```

Copy just the executable to the machine that will run it. It includes the migrations, web assets and email templates. The first run asks for the administrator’s email unless you set `ADMIN_EMAIL`. It creates `purr-data/instance.json` with the secrets and `purr-data/online.sqlite` with the database, saves and logo. Use `PURR_DATA` to choose a persistent private directory. Keep it outside the web root and back it up with the service stopped. To update, stop the process, back up the directory and start the replacement binary with the same directory. It applies outstanding migrations on startup.

For local testing, open `http://localhost:8787`. The default email driver prints codes to the terminal. For a public instance, supply these environment variables **before** registering the first passkey.

| Variable | Value |
|---|---|
| `PURR_ORIGIN` | Public HTTPS origin, for example `https://accounts.example.org` |
| `EMAIL_DRIVER` | `smtp2go` |
| `EMAIL_FROM` | Verified sender, for example `Studio <accounts@example.org>` |
| `SMTP2GO_API_KEY` | Key supplied privately by your process manager |
| `PURR_TRUST_PROXY` | Set to `1` only when the proxy overwrites `X-Real-IP` with the client IP and clients cannot bypass it |

Put an HTTPS reverse proxy in front of the service and forward WebSocket upgrades and request bodies. The process listens on `127.0.0.1:8787` by default. Change that with `PURR_HOST` and `PORT`. Without trusted forwarding, players behind one proxy share its connection limits.

Run one process per data directory. Live lobbies, queues and per-minute counters are held in memory and reset on restart. Standalone matchmaking has no Cloudflare city estimate. Cleanup and email digests run at 04:17 UTC while the process is running. [TURN](turn.md) still needs a relay provider or your own server.

## Connecting a game

Put your instance's address in Project Settings as `online/url`, and the game's ID (the one you gave the setup script) as `online/game`. Then sign in with `Account.sign_in()` and the game is online: see [Connecting a game](connecting.md) for the platform sign-ins, and [the API](../api/index.md) for the rest.

Players can always sign in with a device account. Steam, Game Center and Google Play Games sign-ins each need a little more on your instance, which [Connecting a game](connecting.md#platform-sign-ins) lists.

## Keeping it up to date

New releases of Purr bring fixes and features. `npm run update` in your instance's folder brings in the newest one, keeping your settings: see [Updating](updating.md).
