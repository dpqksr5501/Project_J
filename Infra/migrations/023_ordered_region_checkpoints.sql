BEGIN;

-- Latest confirmed location, scoped to one worker incarnation and character
-- session. No currency receipt, persistent outbox or cross-session replay.
ALTER TABLE pj_region_sessions ADD COLUMN IF NOT EXISTS checkpoint_seq BIGINT NOT NULL DEFAULT 0;
ALTER TABLE pj_region_sessions ADD COLUMN IF NOT EXISTS checkpoint_key UUID;
ALTER TABLE pj_region_sessions ADD COLUMN IF NOT EXISTS checkpoint_at TIMESTAMPTZ;

CREATE OR REPLACE FUNCTION pj_reset_region_checkpoint() RETURNS TRIGGER LANGUAGE plpgsql AS $$
BEGIN
    NEW.checkpoint_seq := 0;
    NEW.checkpoint_key := NULL;
    NEW.checkpoint_at := NULL;
    RETURN NEW;
END;
$$;
CREATE OR REPLACE TRIGGER pj_reset_region_checkpoint BEFORE UPDATE OF session_epoch,worker ON pj_region_sessions
    FOR EACH ROW WHEN (OLD.session_epoch<>NEW.session_epoch OR OLD.worker<>NEW.worker)
    EXECUTE FUNCTION pj_reset_region_checkpoint();

CREATE OR REPLACE FUNCTION pj_region_transfer(p_key UUID,p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    actor UUID := (p_req->>'character_id')::UUID;
    epoch BIGINT := (p_req->>'session_epoch')::BIGINT;
    zone TEXT := p_req->>'zone';
    source INT := (p_req->>'channel')::INT;
    incarnation_id UUID := (p_req->>'worker')::UUID;
    action TEXT := p_req->>'action';
    position_value JSONB := p_req->'position';
    origin pj_world_regions%ROWTYPE;
    dest pj_world_regions%ROWTYPE;
    session_row pj_region_sessions%ROWTYPE;
    principal TEXT;
    seq BIGINT;
    confirmed_at TIMESTAMPTZ;
    issued JSONB;
BEGIN
    IF p_key IS NULL OR action IS NULL OR action NOT IN ('prepare','cancel','checkpoint')
        OR actor IS NULL OR zone IS NULL OR source IS NULL OR incarnation_id IS NULL OR COALESCE(epoch,0)<1
        THEN RETURN '{"status":"INVALID"}'; END IF;
    PERFORM pj_lock_region_actor(actor,zone);
    SELECT * INTO session_row FROM pj_region_sessions WHERE character_id=actor AND zone_id=zone
        AND channel_id=source AND worker=incarnation_id AND session_epoch=epoch FOR UPDATE;
    IF NOT FOUND THEN RETURN '{"status":"CONFLICT"}'; END IF;
    IF action='cancel' THEN
        IF session_row.transfer_id IS DISTINCT FROM (p_req->>'transfer_id')::UUID OR session_row.transfer_id IS NULL
            THEN RETURN '{"status":"STALE"}'; END IF;
        DELETE FROM pj_world_login_tickets WHERE ticket=session_row.pending_ticket AND character_id=actor;
        UPDATE pj_region_sessions SET pending_ticket=NULL,pending_position=NULL WHERE character_id=actor AND zone_id=zone;
        RETURN '{"status":"CANCELLED"}';
    END IF;
    IF action='checkpoint' THEN
        seq := (p_req->>'checkpoint_seq')::BIGINT;
        IF seq IS NULL OR seq<1 THEN RETURN '{"status":"INVALID"}'; END IF;
        -- Drain closes new admissions while this same worker may still settle
        -- its checkpoints. Lock channel then character in login's order.
        SELECT r.* INTO origin FROM pj_world_regions r JOIN pj_world_channels c USING(zone_id,channel_id)
            WHERE r.zone_id=zone AND r.channel_id=source AND c.incarnation=incarnation_id
              AND c.leased_until>clock_timestamp() AND NOT c.is_dungeon FOR SHARE OF c;
        IF NOT FOUND THEN RETURN '{"status":"CONFLICT"}'; END IF;
        PERFORM 1 FROM pj_characters c JOIN pj_accounts a USING(account_id)
            WHERE c.character_id=actor AND c.session_epoch=epoch AND a.status='ACTIVE' FOR SHARE OF c;
        IF NOT FOUND THEN RETURN '{"status":"CONFLICT"}'; END IF;
        IF NOT pj_region_contains(origin,position_value) THEN RETURN '{"status":"INVALID"}'; END IF;
        IF seq<session_row.checkpoint_seq THEN RETURN '{"status":"STALE"}'; END IF;
        IF seq=session_row.checkpoint_seq THEN
            IF session_row.checkpoint_key IS DISTINCT FROM p_key OR session_row.position IS DISTINCT FROM position_value
                THEN RETURN '{"status":"CONFLICT"}'; END IF;
            confirmed_at := session_row.checkpoint_at;
        ELSE
            IF session_row.checkpoint_key=p_key THEN RETURN '{"status":"CONFLICT"}'; END IF;
            UPDATE pj_region_sessions SET position=position_value,checkpoint_seq=seq,
                checkpoint_key=p_key,checkpoint_at=clock_timestamp()
                WHERE character_id=actor AND zone_id=zone RETURNING checkpoint_at INTO confirmed_at;
        END IF;
        RETURN jsonb_build_object('status','OK','checkpoint_seq',seq::TEXT,
            'checkpoint_time',floor(extract(epoch FROM confirmed_at))::BIGINT::TEXT);
    END IF;
    SELECT a.external_sub INTO principal FROM pj_characters c JOIN pj_accounts a USING(account_id)
        WHERE c.character_id=actor AND c.session_epoch=epoch AND a.status='ACTIVE';
    IF NOT FOUND OR principal IS NULL THEN RETURN '{"status":"CONFLICT"}'; END IF;
    SELECT r.* INTO origin FROM pj_world_regions r JOIN pj_world_channels c USING(zone_id,channel_id)
        WHERE r.zone_id=zone AND r.channel_id=source AND c.incarnation=incarnation_id
          AND c.leased_until>clock_timestamp() AND NOT c.draining AND NOT c.is_dungeon;
    IF NOT FOUND THEN RETURN '{"status":"CONFLICT"}'; END IF;
    SELECT * INTO dest FROM pj_world_regions r WHERE r.zone_id=zone AND r.channel_id<>source
        AND pj_region_contains(r,position_value)
        -- Only adjacent rectangles sharing an edge may transfer directly.
        AND (((origin.min_x=r.max_x OR origin.max_x=r.min_x) AND origin.min_y<r.max_y AND origin.max_y>r.min_y)
          OR ((origin.min_y=r.max_y OR origin.max_y=r.min_y) AND origin.min_x<r.max_x AND origin.max_x>r.min_x))
        AND (position_value->>'x')::DOUBLE PRECISION BETWEEN origin.min_x::BIGINT-2000 AND origin.max_x::BIGINT+2000
        AND (position_value->>'y')::DOUBLE PRECISION BETWEEN origin.min_y::BIGINT-2000 AND origin.max_y::BIGINT+2000;
    IF NOT FOUND THEN RETURN '{"status":"OUTSIDE"}'; END IF;
    IF session_row.pending_ticket IS NOT NULL THEN
        SELECT jsonb_build_object('status','OK','endpoint',c.endpoint,'ticket',t.ticket,'channel',t.channel_id)
            INTO issued FROM pj_world_login_tickets t JOIN pj_world_channels c USING(zone_id,channel_id,incarnation)
            WHERE t.ticket=session_row.pending_ticket AND t.expires_at>clock_timestamp()
                AND c.leased_until>clock_timestamp() AND NOT c.draining;
        IF FOUND THEN
            IF session_row.transfer_id=p_key AND session_row.pending_position=position_value THEN RETURN issued; END IF;
            RETURN '{"status":"BUSY"}';
        END IF;
        DELETE FROM pj_world_login_tickets WHERE ticket=session_row.pending_ticket AND character_id=actor;
    END IF;
    IF session_row.transfer_id=p_key THEN RETURN '{"status":"STALE"}'; END IF;
    PERFORM pj_lock_login_fifo(zone,dest.channel_id);
    IF EXISTS (SELECT FROM pj_world_login_queue WHERE zone_id=zone AND region_channel=dest.channel_id
        AND expires_at>clock_timestamp()) THEN RETURN '{"status":"UNAVAILABLE"}'; END IF;
    issued := pj_issue_world_login(principal,actor,zone,dest.channel_id);
    IF issued->>'status'<>'OK' THEN RETURN issued; END IF;
    UPDATE pj_world_login_tickets SET expires_at=clock_timestamp()+INTERVAL '20 seconds'
        WHERE ticket=(issued->>'ticket')::UUID;
    UPDATE pj_region_sessions SET transfer_id=p_key,pending_ticket=(issued->>'ticket')::UUID,pending_position=position_value
        WHERE character_id=actor AND zone_id=zone;
    RETURN issued || jsonb_build_object('channel',dest.channel_id);
END;
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES(23,'Ordered and acknowledged region location checkpoints')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
