-- Entries of the test ledger.
CREATE TABLE plugin_ledger__entries (
    id BIGSERIAL PRIMARY KEY,
    character_id BIGINT NOT NULL,
    amount INTEGER NOT NULL,
    note TEXT NOT NULL DEFAULT ''
);
CREATE INDEX plugin_ledger__entries_character_idx ON plugin_ledger__entries (character_id);
