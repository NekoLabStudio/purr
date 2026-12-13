-- Staff have no relationship to a player's identities, grants or sessions.
CREATE TABLE portal_staff (
	id TEXT PRIMARY KEY,
	email_hash TEXT UNIQUE NOT NULL,
	label TEXT NOT NULL,
	role TEXT NOT NULL
);
CREATE UNIQUE INDEX portal_owner ON portal_staff(role) WHERE role='owner';
CREATE TABLE portal_keys (
	id TEXT PRIMARY KEY,
	staff TEXT NOT NULL REFERENCES portal_staff(id) ON DELETE CASCADE,
	public_key TEXT NOT NULL,
	counter INTEGER NOT NULL,
	created_at INTEGER NOT NULL
);
CREATE INDEX portal_key_owner ON portal_keys(staff);
CREATE TABLE portal_challenges (
	id TEXT PRIMARY KEY,
	challenge TEXT NOT NULL,
	staff TEXT REFERENCES portal_staff(id) ON DELETE CASCADE,
	kind TEXT NOT NULL,
	origin TEXT NOT NULL,
	expires INTEGER NOT NULL
);
CREATE INDEX challenge_expiry ON portal_challenges(expires);
CREATE TABLE portal_sessions (
	token TEXT PRIMARY KEY,
	staff TEXT REFERENCES portal_staff(id) ON DELETE CASCADE,
	account_id TEXT REFERENCES accounts(id) ON DELETE CASCADE,
	email_hash TEXT,
	expires INTEGER NOT NULL,
	CHECK ((staff IS NULL) <> (account_id IS NULL))
);
CREATE INDEX portal_expiry ON portal_sessions(expires);
CREATE TABLE portal_settings (
	name TEXT PRIMARY KEY,
	value TEXT NOT NULL
);
