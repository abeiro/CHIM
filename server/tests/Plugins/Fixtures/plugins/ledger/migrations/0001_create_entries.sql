-- Entries of the test ledger.
CREATE TABLE plugin_ledger_entries (
    id BIGSERIAL PRIMARY KEY,
    character_id BIGINT NOT NULL,
    amount INTEGER NOT NULL,
    note TEXT NOT NULL DEFAULT ''
);
CREATE INDEX plugin_ledger_entries_character_idx ON plugin_ledger_entries (character_id);
