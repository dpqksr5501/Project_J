BEGIN;

-- Directed limits are authored by operators. No client or worker chooses a
-- destination, a cut coordinate, a recovery budget, or a new layout generation.
CREATE TABLE IF NOT EXISTS pj_region_corridors (
    zone_id TEXT NOT NULL,
    receiver INT NOT NULL,
    donor INT NOT NULL,
    axis TEXT NOT NULL CHECK (axis IN ('x','y')),
    direction INT NOT NULL CHECK (direction IN (-1,1)),
    limit_cm INT NOT NULL,
    step_cm INT NOT NULL CHECK (step_cm BETWEEN 500 AND 200000),
    PRIMARY KEY(zone_id,receiver,axis,direction),
    CHECK (receiver<>donor),
    FOREIGN KEY (zone_id,receiver) REFERENCES pj_world_regions(zone_id,channel_id) ON DELETE CASCADE,
    FOREIGN KEY (zone_id,donor) REFERENCES pj_world_regions(zone_id,channel_id) ON DELETE CASCADE
);

CREATE OR REPLACE FUNCTION pj_region_approach(req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    z TEXT := req->>'zone';
    ch INT := (req->>'channel')::INT;
    peer pj_region_corridors%ROWTYPE;
    src pj_world_regions%ROWTYPE;
    dst pj_world_regions%ROWTYPE;
    edge BIGINT;
    next_edge BIGINT;
    distance DOUBLE PRECISION;
BEGIN
    SELECT * INTO peer FROM pj_region_corridors WHERE zone_id=z AND receiver=ch AND axis=req->>'axis'
        AND direction=(req->>'direction')::INT;
    IF NOT FOUND THEN RETURN '{"status":"DISABLED"}'; END IF;
    IF NOT pg_try_advisory_xact_lock(hashtextextended('pj_region_layout:'||z,0))
        THEN RETURN '{"status":"BUSY","reason":"LAYOUT_IN_USE"}'; END IF;
    SELECT * INTO src FROM pj_world_regions WHERE zone_id=z AND channel_id=ch;
    SELECT * INTO dst FROM pj_world_regions WHERE zone_id=z AND channel_id=peer.donor;
    IF src.channel_id IS NULL OR dst.channel_id IS NULL OR src.layout_generation IS DISTINCT FROM (req->>'generation')::BIGINT
        OR NOT EXISTS (SELECT FROM pj_region_sessions s JOIN pj_characters c ON c.character_id=s.character_id
                AND c.session_epoch=s.session_epoch
            JOIN pj_world_channels w ON w.zone_id=s.zone_id AND w.channel_id=s.channel_id AND w.incarnation=s.worker
            WHERE s.zone_id=z AND s.channel_id=ch AND s.character_id=(req->>'character_id')::UUID
              AND s.worker=(req->>'worker')::UUID AND s.session_epoch=(req->>'session_epoch')::BIGINT
              AND s.pending_ticket IS NULL AND w.leased_until>clock_timestamp() AND NOT w.draining AND NOT w.is_dungeon)
        THEN RETURN '{"status":"STALE"}'; END IF;
    IF NOT coalesce(pj_region_contains(src,req->'position'),false) THEN RETURN '{"status":"OUTSIDE"}'; END IF;
    edge := CASE WHEN peer.axis='x' THEN CASE WHEN peer.direction=1 THEN src.max_x ELSE src.min_x END
                                     ELSE CASE WHEN peer.direction=1 THEN src.max_y ELSE src.min_y END END;
    distance := (edge-(req->'position'->>peer.axis)::DOUBLE PRECISION)*peer.direction;
    IF distance IS NULL OR distance NOT BETWEEN 0 AND 20000 OR (peer.limit_cm-edge)*peer.direction<=0
        THEN RETURN '{"status":"OUTSIDE"}'; END IF;
    next_edge := edge + peer.direction*least(peer.step_cm,abs(peer.limit_cm-edge));
    -- Full-span adjacency, both spawns, cooldown, admissions, lease identity,
    -- recovery rows and two independent world ACKs remain mandatory.
    RETURN pj_begin_live_region_cut(z,peer.donor,ch,peer.axis,next_edge::INT,dst.layout_generation,src.layout_generation,0);
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_region_approach(JSONB) FROM PUBLIC;
INSERT INTO pj_schema_migrations(version,description) VALUES(34,'Pre-authorized directional expansion on server-observed approach')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
