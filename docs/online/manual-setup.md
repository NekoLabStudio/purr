# Setting up by hand

`npm run setup` does all of this for you (see [Getting started](getting-started.md)). By hand, from a copy of `online/` in Purr's repository:

```sh
npm install
npx wrangler login
npx wrangler d1 create purr-online              # put the database_id it prints into wrangler.jsonc
npx wrangler d1 migrations apply purr-online --remote
npx wrangler r2 bucket create purr-online-saves
npx wrangler r2 bucket lifecycle add purr-online-saves discarded-saves discarded/ --expire-days 30
```

Set the secrets (each command asks for the value):

```sh
npx wrangler secret put IDENTITY_SECRET     # a long random string; see Secrets
npx wrangler secret put SESSION_SECRET      # another long random string
npx wrangler secret put PORTAL_SECRET       # a separate long random string
npx wrangler secret put ADMIN_EMAIL         # address for first staff enrolment
```

Set the optional ones for the sign-ins, email and TURN you use (see [Secrets](secrets.md)).

List your games under `GAMES` in `wrangler.jsonc` (see [Connecting a game](connecting.md)), and set up [email](email.md). Then deploy:

```sh
npx wrangler deploy
```

`npm test` runs the service's tests.
