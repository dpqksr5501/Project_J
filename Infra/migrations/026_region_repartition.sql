BEGIN;

-- A drained record keeps its last confirmed coordinate and epoch for recovery.
-- A NULL worker matches no transfer/checkpoint writer. The normal redemption
-- path is the only way to assign the next worker and advance the epoch.
ALTER TABLE pj_region_sessions ALTER COLUMN worker DROP NOT NULL;
ALTER TABLE pj_world_regions ADD COLUMN IF NOT EXISTS layout_generation BIGINT NOT NULL DEFAULT 0;

-- A higher heartbeat sequence normally renews an expired incarnation. It
-- must never reactivate a process from before an offline repartition.
-- At most two identities per accepted administrative change, no per-tick history.
CREATE TABLE IF NOT EXISTS pj_retired_region_workers (
    zone_id VARCHAR(64) NOT NULL,
    channel_id INT NOT NULL,
    worker UUID NOT NULL,
    PRIMARY KEY(zone_id,channel_id,worker)
);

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
    IF EXISTS (SELECT FROM pj_retired_region_workers WHERE worker=(p_req->>'worker')::UUID
        AND zone_id=bounds.zone_id AND channel_id=bounds.channel_id)
        THEN RETURN '{"status":"CONFLICT","reason":"REGION_LAYOUT_RETIRED"}'; END IF;
    response := pj_world_channel_heartbeat(p_req);
    IF response->>'status' = 'OK' THEN
        RETURN response || jsonb_build_object('region',to_jsonb(bounds));
    END IF;
    RETURN response;
END;
$$;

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
        -- The source may have been replaced since prepare while the character
        -- epoch is unchanged. Opposite crossings take the two leases in the
        -- same order. No extra channel lock for an ordinary reconnect.
        PERFORM 1 FROM pj_world_channels c WHERE c.zone_id=zone
            AND c.channel_id IN (session_row.channel_id,destination)
            ORDER BY c.channel_id FOR UPDATE;
        IF NOT EXISTS (SELECT FROM pj_world_channels c WHERE c.zone_id=zone
            AND c.channel_id=session_row.channel_id AND c.incarnation=session_row.worker
            AND c.leased_until>clock_timestamp() AND NOT c.is_dungeon)
            THEN RETURN '{"status":"CONFLICT","reason":"REGION_SOURCE_INACTIVE"}'; END IF;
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
    -- Login can wait on the character after both channel rows were locked.
    -- Roll back the entire redemption if either lease elapsed in that wait.
    IF session_row.pending_ticket=token AND EXISTS (SELECT FROM pj_world_channels c
        WHERE c.zone_id=zone AND c.channel_id IN (session_row.channel_id,destination)
          AND c.leased_until<=clock_timestamp()) THEN
        RAISE EXCEPTION 'Region lease expired during handoff' USING ERRCODE='PJ026';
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
WHEN SQLSTATE 'PJ026' THEN
    RETURN '{"status":"CONFLICT","reason":"REGION_LEASE_EXPIRED"}';
END;
$$;

-- Administrative, offline-only application of an edge suggested by
-- Replay-RegionBoundary. Coordinates here are absolute map centimetres.
-- First call with no review. Resubmit the returned review in a separate
-- transaction only after inspection. No heartbeat, RPC or timer calls this.
CREATE OR REPLACE FUNCTION pj_repartition_region_pair(
    p_zone TEXT, p_a INT, p_b INT, p_axis TEXT, p_cut INT,
    p_max_moves BIGINT, p_review JSONB DEFAULT NULL
) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    a pj_world_regions%ROWTYPE;
    b pj_world_regions%ROWTYPE;
    next_a pj_world_regions%ROWTYPE;
    next_b pj_world_regions%ROWTYPE;
    spawn_a INT;
    spawn_b INT;
    moves BIGINT;
    records BIGINT;
    misplaced BIGINT;
    workers JSONB;
    review JSONB;
BEGIN
    IF p_zone IS NULL OR p_zone !~ '^[A-Za-z0-9_]{1,64}$' OR p_a IS NULL OR p_b IS NULL OR p_a=p_b
        OR p_axis IS NULL OR p_axis NOT IN ('x','y') OR p_cut IS NULL OR COALESCE(p_max_moves,-1)<0
        THEN RETURN '{"status":"INVALID"}'; END IF;
    IF NOT pg_try_advisory_xact_lock(hashtextextended('pj_region_layout:' || p_zone,0))
        THEN RETURN '{"status":"BUSY","reason":"LAYOUT_IN_USE"}'; END IF;
    IF EXISTS (SELECT FROM pj_world_channels WHERE zone_id=p_zone AND leased_until>clock_timestamp())
        THEN RETURN '{"status":"BUSY","reason":"ACTIVE_WORKER"}'; END IF;
    IF EXISTS (SELECT FROM pj_world_login_tickets WHERE zone_id=p_zone AND expires_at>clock_timestamp())
        OR EXISTS (SELECT FROM pj_world_login_queue WHERE zone_id=p_zone AND expires_at>clock_timestamp())
        THEN RETURN '{"status":"BUSY","reason":"LIVE_ADMISSION"}'; END IF;
    IF EXISTS (SELECT FROM pj_dungeon_members m JOIN pj_dungeon_instances i USING(instance_id)
        WHERE m.returned_at IS NULL AND m.return_anchor->>'zone_id'=p_zone
          AND m.return_anchor->>'channel_id' IN (p_a::TEXT,p_b::TEXT)
          AND (i.expires_at>clock_timestamp() OR (m.joined_at IS NOT NULL AND i.cleared_at IS NOT NULL)))
        THEN RETURN '{"status":"BUSY","reason":"DUNGEON_RETURN"}'; END IF;

    SELECT * INTO a FROM pj_world_regions WHERE zone_id=p_zone AND channel_id=p_a;
    SELECT * INTO b FROM pj_world_regions WHERE zone_id=p_zone AND channel_id=p_b;
    -- Require a full shared edge: an L-shaped union would acquire new land.
    IF a.channel_id IS NULL OR b.channel_id IS NULL OR NOT (
        (a.min_x=b.min_x AND a.max_x=b.max_x AND (a.max_y=b.min_y OR b.max_y=a.min_y))
        OR (a.min_y=b.min_y AND a.max_y=b.max_y AND (a.max_x=b.min_x OR b.max_x=a.min_x)))
        THEN RETURN '{"status":"INVALID","reason":"NOT_RECTANGULAR"}'; END IF;

    next_a := a;
    next_b := b;
    next_a.min_x := least(a.min_x,b.min_x);
    next_a.max_x := greatest(a.max_x,b.max_x);
    next_a.min_y := least(a.min_y,b.min_y);
    next_a.max_y := greatest(a.max_y,b.max_y);
    next_b.min_x := next_a.min_x;
    next_b.max_x := next_a.max_x;
    next_b.min_y := next_a.min_y;
    next_b.max_y := next_a.max_y;
    spawn_a := CASE WHEN p_axis='x' THEN a.spawn_x ELSE a.spawn_y END;
    spawn_b := CASE WHEN p_axis='x' THEN b.spawn_x ELSE b.spawn_y END;
    IF (spawn_a<p_cut) = (spawn_b<p_cut) THEN RETURN '{"status":"INVALID","reason":"SPAWN_OWNERSHIP"}'; END IF;
    IF p_axis='x' THEN
        IF spawn_a<p_cut THEN next_a.max_x := p_cut; next_b.min_x := p_cut;
        ELSE next_b.max_x := p_cut; next_a.min_x := p_cut; END IF;
    ELSE
        IF spawn_a<p_cut THEN next_a.max_y := p_cut; next_b.min_y := p_cut;
        ELSE next_b.max_y := p_cut; next_a.min_y := p_cut; END IF;
    END IF;
    IF next_a=a THEN RETURN '{"status":"UNCHANGED"}'; END IF;

    SELECT count(*),
        count(*) FILTER (WHERE (s.channel_id=p_a)<>pj_region_contains(next_a,s.position)),
        count(*) FILTER (WHERE NOT pj_region_contains(CASE WHEN s.channel_id=p_a THEN a ELSE b END,s.position))
        INTO records,moves,misplaced
        FROM pj_region_sessions s WHERE s.zone_id=p_zone AND s.channel_id IN (p_a,p_b);
    IF misplaced>0 THEN RETURN '{"status":"CONFLICT","reason":"INVALID_RECOVERY_POINT"}'; END IF;
    IF moves>p_max_moves THEN RETURN jsonb_build_object('status','UNAVAILABLE','reason','MOVE_LIMIT','moves',moves); END IF;
    next_a.layout_generation := a.layout_generation+1;
    next_b.layout_generation := b.layout_generation+1;
    -- A worker may have started and stopped again after the preview even
    -- when the two rectangles and the total number of movers did not change.
    SELECT jsonb_agg(jsonb_build_object('channel',channel_id,'worker',incarnation,
            'population_seq',population_seq::TEXT,'redemption_seq',redemption_seq::TEXT,
            'lease_end',extract(epoch FROM leased_until)::TEXT) ORDER BY channel_id)
        INTO workers FROM pj_world_channels WHERE zone_id=p_zone AND channel_id IN (p_a,p_b);
    review := jsonb_build_object('before',jsonb_build_array(a,b),'after',jsonb_build_array(next_a,next_b),
        'workers',workers,'recovery_records',records,'moves',moves,'limit',p_max_moves);
    IF p_review IS NULL THEN RETURN jsonb_build_object('status','PREVIEW','review',review); END IF;
    IF p_review IS DISTINCT FROM review THEN RETURN '{"status":"STALE"}'; END IF;

    INSERT INTO pj_retired_region_workers(zone_id,channel_id,worker)
        SELECT zone_id,channel_id,incarnation FROM pj_world_channels
        WHERE zone_id=p_zone AND channel_id IN (p_a,p_b)
        ON CONFLICT DO NOTHING;

    -- Shrink A to the old/new intersection first. It still contains A's
    -- spawn, so the existing overlap and spawn checks stay enabled even
    -- for a 90 degree change of axis. Readers see only the committed union.
    UPDATE pj_world_regions SET min_x=greatest(a.min_x,next_a.min_x),min_y=greatest(a.min_y,next_a.min_y),
        max_x=least(a.max_x,next_a.max_x),max_y=least(a.max_y,next_a.max_y)
        WHERE zone_id=p_zone AND channel_id=p_a;
    UPDATE pj_world_regions SET min_x=next_b.min_x,min_y=next_b.min_y,max_x=next_b.max_x,max_y=next_b.max_y,
        layout_generation=next_b.layout_generation WHERE zone_id=p_zone AND channel_id=p_b;
    UPDATE pj_world_regions SET min_x=next_a.min_x,min_y=next_a.min_y,max_x=next_a.max_x,max_y=next_a.max_y,
        layout_generation=next_a.layout_generation WHERE zone_id=p_zone AND channel_id=p_a;
    UPDATE pj_region_sessions SET channel_id=CASE WHEN pj_region_contains(next_a,position) THEN p_a ELSE p_b END,
        worker=NULL,transfer_id=NULL,pending_ticket=NULL,pending_position=NULL
        WHERE zone_id=p_zone AND channel_id IN (p_a,p_b);
    RETURN jsonb_build_object('status','APPLIED','review',review);
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_repartition_region_pair(TEXT,INT,INT,TEXT,INT,BIGINT,JSONB) FROM PUBLIC;

INSERT INTO pj_schema_migrations(version,description) VALUES(26,'Fence handoff leases and preserve recovery points across drained region repartition')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
