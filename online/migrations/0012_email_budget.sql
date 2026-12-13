-- Short-lived connection hashes and send reservations. No raw addresses or codes.
CREATE TABLE email_events (
    category TEXT NOT NULL,
    connection TEXT NOT NULL,
    at INTEGER NOT NULL
);
CREATE INDEX email_events_by_time ON email_events(category, at);
CREATE INDEX email_events_by_connection ON email_events(category, connection, at);
