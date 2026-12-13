BEGIN;

-- Opt in one whole non-dungeon map at a time, with all its workers drained.
-- Empty by default. Coordinates are world centimetres in a shared map origin.
-- Rectangles are half-open, so a shared edge belongs to exactly one worker.
CREATE TABLE IF NOT EXISTS pj_world_regions (
    zone_id VARCHAR(64) NOT NULL CHECK (zone_id ~ '^[A-Za-z0-9_]+$'),
    channel_id INT NOT NULL CHECK (channel_id > 0),
    min_x INT NOT NULL, min_y INT NOT NULL, max_x INT NOT NULL, max_y INT NOT NULL,
    spawn_x INT NOT NULL, spawn_y INT NOT NULL, spawn_z INT NOT NULL,
    spawn_yaw INT NOT NULL DEFAULT 0 CHECK (spawn_yaw BETWEEN -180 AND 180),
    is_entry BOOLEAN NOT NULL DEFAULT FALSE,
    PRIMARY KEY(zone_id,channel_id),
    CHECK (spawn_x >= min_x AND spawn_x < max_x AND spawn_y >= min_y AND spawn_y < max_y)
);
CREATE UNIQUE INDEX IF NOT EXISTS idx_pj_region_entry ON pj_world_regions(zone_id) WHERE is_entry;

CREATE OR REPLACE FUNCTION pj_check_region_layout() RETURNS TRIGGER LANGUAGE plpgsql AS $$
DECLARE
    zone TEXT := COALESCE(NEW.zone_id, OLD.zone_id);
BEGIN
    IF TG_OP = 'UPDATE' AND (NEW.zone_id,NEW.channel_id) IS DISTINCT FROM (OLD.zone_id,OLD.channel_id) THEN
        RAISE EXCEPTION 'Remove and reinsert a region to change its identity';
    END IF;
    PERFORM pg_advisory_xact_lock(hashtextextended('pj_region_layout:' || zone,0));
    IF EXISTS (SELECT 1 FROM pj_world_channels WHERE zone_id=zone AND leased_until>clock_timestamp()) THEN
        RAISE EXCEPTION 'Stop all workers and let their leases expire before editing region layout %',zone;
    END IF;
    IF TG_OP = 'DELETE' THEN RETURN OLD; END IF;
    IF EXISTS (SELECT 1 FROM pj_world_regions r WHERE r.zone_id=zone AND r.channel_id<>NEW.channel_id
        AND NEW.min_x<r.max_x AND NEW.max_x>r.min_x AND NEW.min_y<r.max_y AND NEW.max_y>r.min_y) THEN
        RAISE EXCEPTION 'Region overlaps another worker in %',zone USING ERRCODE='23514';
    END IF;
    RETURN NEW;
END;
$$;
CREATE OR REPLACE TRIGGER pj_check_region_layout
    BEFORE INSERT OR UPDATE OR DELETE ON pj_world_regions FOR EACH ROW EXECUTE FUNCTION pj_check_region_layout();

-- A reservation never changes the committed owner. Only successful ticket
-- consumption can switch the owner and publish a different recovery point.
CREATE TABLE IF NOT EXISTS pj_region_sessions (
    character_id UUID NOT NULL REFERENCES pj_characters(character_id) ON DELETE CASCADE,
    zone_id VARCHAR(64) NOT NULL,
    channel_id INT NOT NULL,
    worker UUID NOT NULL,
    session_epoch BIGINT NOT NULL,
    position JSONB NOT NULL,
    transfer_id UUID,
    pending_ticket UUID,
    pending_position JSONB,
    PRIMARY KEY(character_id,zone_id)
);
ALTER TABLE pj_world_login_queue ADD COLUMN IF NOT EXISTS region_channel INT;
CREATE INDEX IF NOT EXISTS idx_pj_region_fifo ON pj_world_login_queue(zone_id,region_channel,queue_id);

-- NULL means an ordinary map, -1 means a configured map missing its entry.
CREATE OR REPLACE FUNCTION pj_region_owner(p_character UUID,p_zone TEXT) RETURNS INT LANGUAGE sql STABLE AS $$
    SELECT CASE WHEN EXISTS (SELECT FROM pj_world_regions WHERE zone_id=p_zone) THEN COALESCE(
        (SELECT r.channel_id FROM pj_region_sessions s JOIN pj_world_regions r USING(zone_id,channel_id)
            WHERE s.character_id=p_character AND s.zone_id=p_zone),
        (SELECT channel_id FROM pj_world_regions WHERE zone_id=p_zone AND is_entry),-1) END;
$$;

CREATE OR REPLACE FUNCTION pj_region_heartbeat(p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    bounds pj_world_regions%ROWTYPE;
    response JSONB;
BEGIN
    PERFORM pg_advisory_xact_lock_shared(hashtextextended('pj_region_layout:' || (p_req->>'zone'),0));
    IF NOT EXISTS (SELECT FROM pj_world_regions WHERE zone_id=p_req->>'zone') THEN
        IF p_req ? 'region_version' THEN RETURN '{"status":"CONFLICT"}'; END IF;
        RETURN pj_world_channel_heartbeat(p_req);
    END IF;
    SELECT * INTO bounds FROM pj_world_regions WHERE zone_id=p_req->>'zone' AND channel_id=(p_req->>'channel')::INT;
    IF NOT FOUND OR p_req->>'region_version' IS DISTINCT FROM '1' OR (p_req->>'is_dungeon')::BOOLEAN
        OR NOT EXISTS (SELECT FROM pj_world_regions WHERE zone_id=bounds.zone_id AND is_entry)
        THEN RETURN '{"status":"CONFLICT"}'; END IF;
    response := pj_world_channel_heartbeat(p_req);
    IF response->>'status' = 'OK' THEN
        RETURN response || jsonb_build_object('region',to_jsonb(bounds));
    END IF;
    RETURN response;
END;
$$;

-- Layout readers can run together. In a region map serialize the same
-- character before choosing its owner. Never acquire both origin and
-- destination FIFO locks: two opposite crossings must be independent.
CREATE OR REPLACE FUNCTION pj_lock_region_actor(p_character UUID,p_zone TEXT)
RETURNS VOID LANGUAGE plpgsql AS $$
BEGIN
    PERFORM pg_advisory_xact_lock_shared(hashtextextended('pj_region_layout:' || p_zone,0));
    PERFORM pg_advisory_xact_lock(hashtextextended('pj_region_actor:' || p_zone || ':' || p_character::TEXT,0));
END;
$$;

CREATE OR REPLACE FUNCTION pj_lock_login_fifo(p_zone TEXT,p_region INT)
RETURNS VOID LANGUAGE sql AS $$
    SELECT pg_advisory_xact_lock(hashtextextended('pj_world_login_queue:' || p_zone ||
        COALESCE(':' || p_region::TEXT,''),0));
$$;

CREATE OR REPLACE FUNCTION pj_lock_admission(p_character UUID,p_zone TEXT)
RETURNS INT LANGUAGE plpgsql AS $$
DECLARE target INT;
BEGIN
    PERFORM pj_lock_region_actor(p_character,p_zone);
    target := pj_region_owner(p_character,p_zone);
    PERFORM pj_lock_login_fifo(p_zone,target);
    RETURN target;
END;
$$;

-- Region maps pin ordinary logins to their last committed worker. Reuse the
-- queue, ownership, capacity reservation and ticket contracts from 012/014.
CREATE OR REPLACE FUNCTION pj_route_or_enqueue_channel(
    p_account_id UUID, p_character_id UUID, p_zone TEXT, p_preferred_channel INT)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    principal TEXT;
    candidate RECORD;
    issued JSONB;
    q_id BIGINT;
    q_pos BIGINT;
    target INT;
BEGIN
    IF p_account_id IS NULL OR p_character_id IS NULL OR COALESCE(length(p_zone), 0) NOT BETWEEN 1 AND 64 THEN
        RETURN jsonb_build_object('status', 'INVALID');
    END IF;
    SELECT a.external_sub INTO principal FROM pj_characters c JOIN pj_accounts a USING (account_id)
        WHERE c.character_id = p_character_id AND c.account_id = p_account_id AND a.status = 'ACTIVE';
    IF NOT FOUND THEN RETURN jsonb_build_object('status', 'CONFLICT'); END IF;

    target := pj_lock_admission(p_character_id,p_zone);
    IF target = -1 THEN RETURN '{"status":"UNAVAILABLE"}'; END IF;
    SELECT queue_id INTO q_id FROM pj_world_login_queue
        WHERE zone_id = p_zone AND character_id = p_character_id AND expires_at > clock_timestamp();
    IF q_id IS NOT NULL THEN
        -- A polling client can outlive an offline layout change. Keep the
        -- authenticated slot, but count it in the new owner's queue.
        UPDATE pj_world_login_queue SET region_channel=target
            WHERE queue_id=q_id AND region_channel IS DISTINCT FROM target;
    END IF;
    IF NOT EXISTS (SELECT 1 FROM pj_world_login_queue
        WHERE zone_id = p_zone AND expires_at > clock_timestamp() AND (q_id IS NULL OR queue_id < q_id)
            AND region_channel IS NOT DISTINCT FROM target)
    THEN
        FOR candidate IN
            SELECT c.channel_id, c.population, c.capacity FROM pj_world_channels c
            CROSS JOIN LATERAL (
                SELECT c.population + count(*) AS occupied FROM pj_world_login_tickets t
                WHERE t.zone_id = c.zone_id AND t.channel_id = c.channel_id AND t.incarnation = c.incarnation
                    AND t.expires_at > clock_timestamp() AND t.character_id <> p_character_id
            ) slots
            WHERE c.zone_id = p_zone AND NOT c.is_dungeon AND NOT c.draining
                AND (target IS NULL OR c.channel_id = target)
                AND c.leased_until > clock_timestamp() AND slots.occupied < c.capacity
            ORDER BY CASE WHEN c.channel_id = p_preferred_channel AND slots.occupied * 100 < c.capacity::BIGINT * 85 THEN 0 ELSE 1 END,
                slots.occupied::DOUBLE PRECISION / c.capacity, c.channel_id
            LIMIT 1
        LOOP
            issued := pj_issue_world_login(principal, p_character_id, p_zone, candidate.channel_id);
            IF issued->>'status' = 'OK' THEN
                DELETE FROM pj_world_login_queue WHERE zone_id = p_zone AND character_id = p_character_id;
                RETURN issued || jsonb_build_object('status','ROUTED','zone',p_zone,'channel',candidate.channel_id,
                    'population',candidate.population,'capacity',candidate.capacity);
            END IF;
            -- Avoid holding one channel lock while acquiring another. The
            -- following poll can re-rank the channels once reservations change.
            EXIT;
        END LOOP;
    END IF;

    IF q_id IS NULL THEN
        -- Only a new slot needs the map-wide 4096 bound. Existing polls,
        -- cancellations, immediate admissions and transfers stay independent.
        IF target IS NOT NULL THEN PERFORM pj_lock_login_fifo(p_zone,NULL); END IF;
        WITH expired AS (
            SELECT queue_id FROM pj_world_login_queue WHERE zone_id=p_zone AND expires_at <= clock_timestamp()
            ORDER BY expires_at LIMIT 64 FOR UPDATE SKIP LOCKED
        )
        DELETE FROM pj_world_login_queue q USING expired e WHERE q.queue_id = e.queue_id;
        IF (SELECT count(*) FROM pj_world_login_queue WHERE zone_id = p_zone AND expires_at > clock_timestamp()) >= 4096
        THEN RETURN jsonb_build_object('status','UNAVAILABLE'); END IF;
        DELETE FROM pj_world_login_queue WHERE zone_id = p_zone AND character_id = p_character_id
            AND expires_at <= clock_timestamp();
        INSERT INTO pj_world_login_queue(account_id, character_id, zone_id, region_channel)
            VALUES(p_account_id,p_character_id,p_zone,target) RETURNING queue_id INTO q_id;
    END IF;
    SELECT count(*) INTO q_pos FROM pj_world_login_queue
        WHERE zone_id = p_zone AND region_channel IS NOT DISTINCT FROM target AND queue_id <= q_id AND expires_at > clock_timestamp();
    RETURN jsonb_build_object('status','QUEUED','zone',p_zone,'position',q_pos,'retry_after_sec',3);
END;
$$;

-- Replace both public entry paths from 014. The outer authenticated slot
-- check must use the same lock as routing or it serializes all regions.
CREATE OR REPLACE FUNCTION pj_player_channel_route(
    p_external text, p_character uuid, p_zone text, p_channel int, p_slot bigint, p_cancel boolean)
RETURNS jsonb LANGUAGE plpgsql AS $$
DECLARE
    owner_id uuid;
    reply jsonb;
    slot bigint;
BEGIN
    SELECT a.account_id INTO owner_id FROM pj_accounts a JOIN pj_characters c USING (account_id)
        WHERE a.external_sub = p_external AND a.status = 'ACTIVE' AND c.character_id = p_character;
    IF NOT FOUND THEN RETURN jsonb_build_object('status','CONFLICT'); END IF;
    IF p_zone IS NULL OR length(p_zone) NOT BETWEEN 1 AND 64 OR p_channel IS NULL OR p_channel < 1 THEN
        RETURN jsonb_build_object('status','INVALID');
    END IF;
    PERFORM pj_lock_admission(p_character,p_zone);
    IF p_slot IS NOT NULL OR p_cancel THEN
        PERFORM 1 FROM pj_world_login_queue WHERE zone_id = p_zone AND character_id = p_character
            AND queue_id = p_slot AND expires_at > clock_timestamp() FOR UPDATE;
        IF NOT FOUND THEN RETURN jsonb_build_object('status','EXPIRED'); END IF;
        IF p_cancel THEN
            DELETE FROM pj_world_login_queue WHERE queue_id = p_slot;
            RETURN jsonb_build_object('status','CANCELLED');
        END IF;
    END IF;
    reply := pj_route_or_enqueue_channel(owner_id, p_character, p_zone, p_channel);
    IF reply->>'status' = 'QUEUED' THEN
        UPDATE pj_world_login_queue SET expires_at = clock_timestamp() + interval '30 seconds'
            WHERE zone_id = p_zone AND character_id = p_character RETURNING queue_id INTO slot;
        reply := reply || jsonb_build_object('slot', slot::text);
    END IF;
    RETURN reply;
END;
$$;
-- Exact-endpoint travel also shares the world queue. A verified dungeon member may
-- return to their saved anchor, with the usual capacity and redemption checks intact.
CREATE OR REPLACE FUNCTION pj_issue_player_exact_login(p_external text, p_character uuid, p_zone text, p_channel int)
RETURNS jsonb LANGUAGE plpgsql AS $$
DECLARE
    target int;
    head_character uuid;
    issued jsonb;
BEGIN
    PERFORM 1 FROM pj_accounts a JOIN pj_characters c USING (account_id)
        WHERE a.external_sub=p_external AND a.status='ACTIVE' AND c.character_id=p_character;
    IF NOT FOUND THEN RETURN jsonb_build_object('status','CONFLICT'); END IF;
    target := pj_lock_admission(p_character,p_zone);
    IF target <> p_channel THEN RETURN '{"status":"UNAVAILABLE"}'; END IF;
    SELECT character_id INTO head_character FROM pj_world_login_queue
        WHERE zone_id=p_zone AND region_channel IS NOT DISTINCT FROM target
          AND expires_at>clock_timestamp() ORDER BY queue_id LIMIT 1;
    IF FOUND AND head_character <> p_character AND NOT EXISTS (
        SELECT 1 FROM pj_world_channels WHERE zone_id=p_zone AND channel_id=p_channel AND is_dungeon
    ) AND NOT EXISTS (
        SELECT 1 FROM pj_dungeon_members m JOIN pj_dungeon_instances i USING (instance_id)
        WHERE m.character_id=p_character AND m.joined_at IS NOT NULL AND m.returned_at IS NULL
            AND i.cleared_at IS NOT NULL AND m.return_anchor->>'zone_id'=p_zone
            AND m.return_anchor->>'channel_id'=p_channel::text
    ) THEN RETURN jsonb_build_object('status','UNAVAILABLE'); END IF;
    issued := pj_issue_world_login(p_external,p_character,p_zone,p_channel);
    IF issued->>'status'='OK' THEN
        DELETE FROM pj_world_login_queue WHERE zone_id=p_zone AND character_id=p_character;
    END IF;
    RETURN issued;
END;
$$;

CREATE OR REPLACE FUNCTION pj_region_contains(r pj_world_regions,p JSONB) RETURNS BOOLEAN LANGUAGE sql IMMUTABLE AS $$
    SELECT COALESCE((p->>'x')::DOUBLE PRECISION >= r.min_x AND (p->>'x')::DOUBLE PRECISION < r.max_x
        AND (p->>'y')::DOUBLE PRECISION >= r.min_y AND (p->>'y')::DOUBLE PRECISION < r.max_y
        AND abs((p->>'z')::DOUBLE PRECISION) <= 2147483648 AND abs((p->>'yaw')::DOUBLE PRECISION) <= 180, FALSE);
$$;

-- Only an authenticated world server supplies a position. The database
-- determines the destination. There is no client-supplied destination channel.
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
    SELECT a.external_sub INTO principal FROM pj_characters c JOIN pj_accounts a USING(account_id)
        WHERE c.character_id=actor AND c.session_epoch=epoch AND a.status='ACTIVE';
    IF NOT FOUND OR principal IS NULL THEN RETURN '{"status":"CONFLICT"}'; END IF;
    SELECT r.* INTO origin FROM pj_world_regions r JOIN pj_world_channels c USING(zone_id,channel_id)
        WHERE r.zone_id=zone AND r.channel_id=source AND c.incarnation=incarnation_id
          AND c.leased_until>clock_timestamp() AND NOT c.draining AND NOT c.is_dungeon;
    IF NOT FOUND THEN RETURN '{"status":"CONFLICT"}'; END IF;
    IF action='checkpoint' THEN
        IF NOT pj_region_contains(origin,position_value) THEN RETURN '{"status":"INVALID"}'; END IF;
        UPDATE pj_region_sessions SET position=position_value WHERE character_id=actor AND zone_id=zone;
        RETURN '{"status":"OK"}';
    END IF;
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

-- The existing redemption path retains channel ordering, capacity accounting,
-- dungeon join/return checks, epoch retirement, chat and commerce projections.
CREATE OR REPLACE FUNCTION pj_redeem_region_login(p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    zone TEXT := p_req->>'zone';
    destination INT := (p_req->>'channel')::INT;
    token UUID := (p_req->>'ticket')::UUID;
    actor UUID;
    current_epoch BIGINT;
    session_row pj_region_sessions%ROWTYPE;
    bounds pj_world_regions%ROWTYPE;
    arrival JSONB;
    reply JSONB;
BEGIN
    PERFORM pg_advisory_xact_lock_shared(hashtextextended('pj_region_layout:' || zone,0));
    IF NOT EXISTS (SELECT FROM pj_world_regions WHERE zone_id=zone) THEN
        IF p_req ? 'region_version' THEN RETURN '{"status":"CONFLICT","reason":"REGION_CONFIGURATION"}'; END IF;
        RETURN pj_redeem_world_login_with_social(p_req);
    END IF;
    SELECT * INTO bounds FROM pj_world_regions WHERE zone_id=zone AND channel_id=destination;
    IF NOT FOUND OR p_req->>'region_version' IS DISTINCT FROM '1' OR p_req ? 'dungeon_instance'
        THEN RETURN '{"status":"CONFLICT","reason":"REGION_CONFIGURATION"}'; END IF;
    SELECT character_id INTO actor FROM pj_world_login_tickets
        WHERE ticket=token AND zone_id=zone AND channel_id=destination;
    IF NOT FOUND THEN RETURN '{"status":"CONFLICT","reason":"TICKET_NOT_FOUND"}'; END IF;
    PERFORM pj_lock_region_actor(actor,zone);
    SELECT * INTO session_row FROM pj_region_sessions WHERE character_id=actor AND zone_id=zone FOR UPDATE;
    IF session_row.pending_ticket=token THEN
        IF p_req ? 'return_nonce' OR NOT pj_region_contains(bounds,session_row.pending_position)
            THEN RETURN '{"status":"CONFLICT","reason":"REGION_TRANSFER"}'; END IF;
        arrival := session_row.pending_position;
    ELSE
        IF pj_region_owner(actor,zone) IS DISTINCT FROM destination THEN
            RETURN '{"status":"CONFLICT","reason":"REGION_OWNER"}';
        END IF;
        IF session_row.channel_id=destination AND pj_region_contains(bounds,session_row.position) THEN
            arrival := session_row.position;
        ELSE
            arrival := jsonb_build_object('x',bounds.spawn_x,'y',bounds.spawn_y,'z',bounds.spawn_z,'yaw',bounds.spawn_yaw);
        END IF;
    END IF;
    reply := pj_redeem_world_login_with_social(p_req);
    IF reply->>'status' IS DISTINCT FROM 'OK' THEN RETURN reply; END IF;
    current_epoch := (reply->>'epoch')::BIGINT;
    -- Check after the ordinary redemption has locked the character. Raising
    -- rolls back ticket consumption, occupancy and epoch in this same block.
    IF session_row.pending_ticket=token AND current_epoch<>session_row.session_epoch+1 THEN
        RAISE EXCEPTION 'Source lease superseded' USING ERRCODE='PJ021';
    END IF;
    IF session_row.pending_ticket IS NOT NULL AND session_row.pending_ticket<>token THEN
        DELETE FROM pj_world_login_tickets WHERE ticket=session_row.pending_ticket AND character_id=actor;
    END IF;
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(actor,zone,destination,(p_req->>'worker')::UUID,current_epoch,arrival)
        ON CONFLICT(character_id,zone_id) DO UPDATE SET
            channel_id=EXCLUDED.channel_id,worker=EXCLUDED.worker,session_epoch=EXCLUDED.session_epoch,
            position=EXCLUDED.position,transfer_id=NULL,pending_ticket=NULL,pending_position=NULL;
    DELETE FROM pj_world_login_queue WHERE zone_id=zone AND character_id=actor;
    RETURN reply || jsonb_build_object('region_position',arrival);
EXCEPTION WHEN SQLSTATE 'PJ021' THEN
    RETURN '{"status":"CONFLICT","reason":"REGION_SESSION_REPLACED"}';
END;
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES (21,'Optional world region ownership and reserved boundary travel')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
