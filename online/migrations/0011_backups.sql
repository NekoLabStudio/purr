-- One target per instance. A lease prevents a manual and a scheduled run overlapping.
CREATE TABLE backup_target (
	id INTEGER PRIMARY KEY CHECK (id = 1),
	recipient TEXT NOT NULL,
	config TEXT,
	slot INTEGER,
	lease TEXT,
	started INTEGER,
	success INTEGER,
	snapshot TEXT,
	error TEXT
);
