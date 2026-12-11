-- One row per blessing: a prayer the game reported (event_id set) or a blessing an NPC granted.
CREATE TABLE plugin_shrine_blessings_log (
    id BIGSERIAL PRIMARY KEY,
    event_id BIGINT UNIQUE,
    playthrough_id TEXT NOT NULL,
    gamets BIGINT NOT NULL,
    deity TEXT NOT NULL,
    granted_by TEXT
);

CREATE INDEX plugin_shrine_blessings_log_recent ON plugin_shrine_blessings_log (playthrough_id, gamets DESC);
