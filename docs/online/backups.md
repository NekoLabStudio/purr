# Encrypted backups

An instance can send encrypted snapshots to an S3-compatible bucket on a schedule. The same snapshot can restore a standalone server or a Cloudflare Worker. The backup bucket should be private and separate from the instance’s own saves bucket. Keep independent access to it in case the instance is lost.

## Set up a destination

1. Sign in to the [account website](getting-started.md#staff-sign-in) as the initial owner. Open **Backups** and choose **Generate and download recovery key**. Confirm with your passkey. Put the recovery file somewhere safe, separate from the server and bucket. **It is only available once.** Anyone with that file and a snapshot can recover the instance’s secrets and player data.
2. Choose **Continue after saving the file**. The owner or an administrator can now configure the destination. Enter the HTTPS endpoint without the bucket, such as `https://s3.eu-west-2.amazonaws.com`, the signing region, bucket, folder prefix and a dedicated access key and secret. The service uses path-style S3 requests signed with Signature Version 4. It needs permission to put objects in that prefix. Use a different credential for downloading backups.
3. Choose manual, every 6 or 12 hours, daily, weekly, monthly or a custom interval in whole hours. Times are UTC. For weekly runs choose the weekday. Monthly backups run on the first. The service checks at seven minutes past each hour and catches up on the most recent missed run. The first check after saving a schedule runs a backup. Set **Manual** to pause automatic runs.
4. Save, choose **Back up now** and check the last successful folder. Try a restore before relying on the schedule. Use the bucket’s lifecycle settings to expire older snapshots, including incomplete uploads. Retain each previous recovery file until all snapshots made with it have expired.

The server keeps the public key and separate authentication material, with the latter encrypted under the [portal key](secrets.md#website-credentials). It generates a fresh P-256 key pair per snapshot and derives an AES-256-GCM key with ECDH and HKDF-SHA-256. Each part is encrypted and authenticated before upload. The service uploads the encrypted inventory in `manifest.json` last. A folder without it is incomplete. Replacing the recovery key clears the destination settings and leaves existing snapshots encrypted under the old key.

## What a snapshot holds

- The service database, including accounts, identity hashes, device grants, moderation, scores, stats, feedback, crashes, live configuration, staff accounts, registered passkey public keys and website settings.
- Current saves, earlier versions, discarded saves still held by the service, their metadata and the uploaded logo.
- Deployment variables and **all Purr service secrets**, including current and previous identity keys, session and portal keys, the owner address, platform, email and TURN credentials, encrypted web overrides and the backup destination and its credentials.

Keep the instance’s source folder separately for custom email templates, deployment configuration and rate limit bindings. Credentials for the infrastructure itself, DNS, TLS certificates, the recovery file and staff devices’ private passkeys stay outside the service. Live connections, web sessions, one-time codes and pending challenges are transient. Restoring older data can bring back revoked grants, staff access and deleted accounts. Reconcile changes since the snapshot before allowing traffic.

The database is read in one batch. Saves are read separately, so choose a quiet time and suspend writes for a migration. One run must fit the host’s memory and request limits, including one storage read and one upload per object. Check **Backups** for failures. A failed run leaves the last successful snapshot in place and is retried on the next scheduled check.

## Restore into a new directory

Download a complete snapshot folder, including `manifest.json` and every numbered `.bin` file. Use a [standalone executable](getting-started.md#standalone-server) built from the corresponding service release. Run the following offline, with a destination that does not yet exist.

```sh
./dist/purr-online restore ./snapshot ./purr-recovery-KEY.json ./restored
```

The command verifies each part before publishing the new directory. A wrong key, damaged part or existing destination stops recovery. The restored directory contains **decrypted data and secrets**. Keep it private and outside source control.

To serve it on one machine, use `PURR_DATA=./restored ./dist/purr-online` with the [public hosting settings](getting-started.md#standalone-server). A Worker’s Cloudflare email binding is only available on Workers. Configure SMTP2GO when moving to standalone. Use the same public hostname for staff passkeys. The backup schedule is restored too, so keep a test recovery offline.

## Restore to Cloudflare

Prepare a **fresh** Worker target with an empty migrated D1 database and empty R2 bucket as described in [manual setup](manual-setup.md). Keep traffic off it. Set the new resource names, bindings and Worker name in a separate copy of the instance folder. Keep the email binding if using Cloudflare Email Sending. From that folder with Bun installed, check the import plan first.

```sh
npm ci
npm run restore:worker -- /path/to/restored
```

The default run only reads local files. To import, sign in to Wrangler and supply `R2_ACCOUNT_ID`, `R2_ACCESS_KEY_ID` and `R2_SECRET_ACCESS_KEY` privately for the new bucket. These credentials need to list and write objects. Replace `new-worker-name` with the exact name in the new configuration.

```sh
npm run restore:worker -- /path/to/restored --apply new-worker-name
```

This checks that the targets are empty, uploads the saves and branding, imports the database, updates the local Worker variables and deploys with the recovered secrets. Cloudflare resources cannot be restored in a single transaction. If a step fails after uploading starts, inspect the incomplete target and retry with fresh resources. Verify sign-in, save data, email and backups before switching traffic.
