BEGIN;

-- Occupied moves are explicit. A normal live cut still cannot evict players.
ALTER TABLE pj_region_live_cuts ADD COLUMN IF NOT EXISTS active_limit INT;
ALTER TABLE pj_region_live_cuts ADD COLUMN IF NOT EXISTS active_moved INT;
ALTER TABLE pj_region_live_cuts ADD COLUMN IF NOT EXISTS receiver_synced BOOLEAN;
ALTER TABLE pj_world_login_tickets ADD COLUMN IF NOT EXISTS region_cut UUID;
ALTER TABLE pj_world_login_tickets ADD COLUMN IF NOT EXISTS region_epoch BIGINT;
ALTER TABLE pj_world_login_tickets ADD COLUMN IF NOT EXISTS region_generation BIGINT;

-- The replaced process may wake up after the next worker has also timed out.
-- Its sequence counter is not proof of ownership. Reuse the existing retired
-- worker fence, without rewriting every saved position on a busy channel.
CREATE OR REPLACE FUNCTION pj_fence_replaced_region_worker() RETURNS TRIGGER LANGUAGE plpgsql AS $$
BEGIN
    IF EXISTS (SELECT FROM pj_world_regions WHERE zone_id=OLD.zone_id AND channel_id=OLD.channel_id) THEN
        INSERT INTO pj_retired_region_workers(zone_id,channel_id,worker)
            VALUES(OLD.zone_id,OLD.channel_id,OLD.incarnation) ON CONFLICT DO NOTHING;
    END IF;
    RETURN NEW;
END;
$$;
CREATE OR REPLACE TRIGGER pj_fence_replaced_region_worker AFTER UPDATE OF incarnation ON pj_world_channels
    FOR EACH ROW WHEN (OLD.incarnation<>NEW.incarnation) EXECUTE FUNCTION pj_fence_replaced_region_worker();

-- A fresh login can replace an unconsumed travel ticket after a lost RPC or
-- receiver crash. Never let the replacement inherit the old ticket's fence.
CREATE OR REPLACE FUNCTION pj_reset_cut_login() RETURNS TRIGGER LANGUAGE plpgsql AS $$
BEGIN
    NEW.region_cut := NULL;
    NEW.region_epoch := NULL;
    NEW.region_generation := NULL;
    RETURN NEW;
END;
$$;
CREATE OR REPLACE TRIGGER pj_reset_cut_login BEFORE UPDATE OF ticket ON pj_world_login_tickets
    FOR EACH ROW WHEN (OLD.ticket<>NEW.ticket AND OLD.region_cut IS NOT NULL) EXECUTE FUNCTION pj_reset_cut_login();

CREATE OR REPLACE FUNCTION pj_begin_occupied_region_cut(p_zone TEXT,p_donor INT,p_receiver INT,p_axis TEXT,p_cut INT,
    p_donor_generation BIGINT,p_receiver_generation BIGINT,p_recovery_limit INT,p_active_limit INT)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE response JSONB;
BEGIN
    IF coalesce(p_active_limit,0) NOT BETWEEN 1 AND 16 OR p_active_limit>p_recovery_limit
        THEN RETURN '{"status":"INVALID"}'; END IF;
    response := pj_begin_live_region_cut(p_zone,p_donor,p_receiver,p_axis,p_cut,p_donor_generation,
        p_receiver_generation,p_recovery_limit);
    IF response->>'status'='PENDING' THEN
        UPDATE pj_region_live_cuts SET active_limit=p_active_limit,expires_at=clock_timestamp()+INTERVAL '35 seconds'
            WHERE zone_id=p_zone AND cut_id=(response->>'cut_id')::UUID
            RETURNING response || jsonb_build_object('expires_at',expires_at,'active_limit',active_limit) INTO response;
    END IF;
    RETURN response;
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_begin_occupied_region_cut(TEXT,INT,INT,TEXT,INT,BIGINT,BIGINT,INT,INT) FROM PUBLIC;

-- Reuse the normal lease, layout, recovery CAS and social login transactions.
DO $$
BEGIN
    IF to_regprocedure('pj_heartbeat_before_occupied_cut(jsonb)') IS NULL THEN
        ALTER FUNCTION pj_region_heartbeat(JSONB) RENAME TO pj_heartbeat_before_occupied_cut;
    END IF;
    IF to_regprocedure('pj_login_before_occupied_cut(jsonb)') IS NULL THEN
        ALTER FUNCTION pj_redeem_region_login(JSONB) RENAME TO pj_login_before_occupied_cut;
    END IF;
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_heartbeat_before_occupied_cut(JSONB),pj_login_before_occupied_cut(JSONB) FROM PUBLIC;

CREATE OR REPLACE FUNCTION pj_redeem_region_login(p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE t pj_world_login_tickets%ROWTYPE; response JSONB;
BEGIN
    SELECT * INTO t FROM pj_world_login_tickets WHERE ticket=(p_req->>'ticket')::UUID AND region_cut IS NOT NULL;
    IF NOT FOUND THEN RETURN pj_login_before_occupied_cut(p_req); END IF;
    PERFORM pj_lock_region_actor(t.character_id,t.zone_id);
    IF p_req ? 'return_nonce' OR p_req ? 'dungeon_instance' OR NOT EXISTS (
        SELECT FROM pj_region_sessions s JOIN pj_world_regions r USING(zone_id,channel_id)
        JOIN pj_region_live_cuts c USING(zone_id)
        WHERE s.zone_id=t.zone_id AND s.channel_id=t.channel_id AND s.character_id=t.character_id
            AND s.worker IS NULL AND s.session_epoch=t.region_epoch AND r.layout_generation=t.region_generation
            AND c.cut_id=t.region_cut AND c.state='APPLIED' AND c.receiver_synced AND c.receiver_worker=t.incarnation)
        THEN RETURN '{"status":"CONFLICT","reason":"REGION_CUT_STALE"}'; END IF;
    response := pj_login_before_occupied_cut(p_req);
    -- Check after obtaining the character row lock. Roll back consumption,
    -- population, social binding and the epoch together on a concurrent login.
    IF response->>'status'='OK' AND ((response->>'epoch')::BIGINT IS DISTINCT FROM t.region_epoch+1
        OR t.expires_at<=clock_timestamp() OR NOT EXISTS (SELECT FROM pj_world_channels w WHERE w.zone_id=t.zone_id
            AND w.channel_id=t.channel_id AND w.incarnation=t.incarnation AND w.leased_until>clock_timestamp()))
        THEN RAISE SQLSTATE 'PJ032'; END IF;
    RETURN response;
EXCEPTION WHEN SQLSTATE 'PJ032' THEN RETURN '{"status":"CONFLICT","reason":"REGION_CUT_STALE"}';
END;
$$;

-- Called only from the final donor heartbeat under the exclusive layout lock.
-- Failure of any one reservation rolls back both rectangles and every ticket.
CREATE OR REPLACE FUNCTION pj_issue_cut_logins(c pj_region_live_cuts,players JSONB) RETURNS VOID LANGUAGE plpgsql AS $$
DECLARE
    p JSONB;
    actor UUID;
    epoch BIGINT;
    principal TEXT;
    issued JSONB;
    origin pj_world_regions%ROWTYPE := jsonb_populate_record(NULL::pj_world_regions,c.donor_before);
    dest pj_world_regions%ROWTYPE := jsonb_populate_record(NULL::pj_world_regions,c.receiver_after);
BEGIN
    IF jsonb_array_length(players) NOT BETWEEN 1 AND c.active_limit OR
        (SELECT count(DISTINCT (x->>'id')::UUID) FROM jsonb_array_elements(players) x)<>jsonb_array_length(players)
        THEN RAISE SQLSTATE 'PJ032'; END IF;
    FOR p IN SELECT x FROM jsonb_array_elements(players) x ORDER BY (x->>'id')::UUID LOOP
        actor := (p->>'id')::UUID;
        epoch := (p->>'epoch')::BIGINT;
        IF NOT pj_region_contains(origin,p->'position') OR NOT pj_region_contains(dest,p->'position')
            OR NOT c.recovery_plan @> jsonb_build_array(jsonb_build_object(
                'character_id',actor,'worker',c.donor_worker,'session_epoch',epoch)) THEN RAISE SQLSTATE 'PJ032'; END IF;
        SELECT a.external_sub INTO principal FROM pj_characters pc JOIN pj_accounts a USING(account_id)
            WHERE pc.character_id=actor AND pc.session_epoch=epoch AND a.status='ACTIVE' FOR UPDATE OF pc;
        IF NOT FOUND THEN RAISE SQLSTATE 'PJ032'; END IF;
        -- Immediately fence old gameplay RPCs as well as checkpoint writes.
        UPDATE pj_characters SET session_epoch=epoch+1 WHERE character_id=actor;
        UPDATE pj_region_sessions SET position=p->'position',session_epoch=epoch+1
            WHERE zone_id=c.zone_id AND channel_id=c.receiver AND worker IS NULL
              AND character_id=actor AND session_epoch=epoch;
        IF NOT FOUND THEN RAISE SQLSTATE 'PJ032'; END IF;
        issued := pj_issue_world_login(principal,actor,c.zone_id,c.receiver);
        IF issued->>'status' IS DISTINCT FROM 'OK' THEN RAISE SQLSTATE 'PJ032'; END IF;
        UPDATE pj_world_login_tickets SET region_cut=c.cut_id,region_epoch=epoch+1,
            region_generation=dest.layout_generation,expires_at=clock_timestamp()+INTERVAL '24 seconds'
            WHERE ticket=(issued->>'ticket')::UUID AND incarnation=c.receiver_worker;
        IF NOT FOUND THEN RAISE SQLSTATE 'PJ032'; END IF;
    END LOOP;
    IF c.expires_at<=clock_timestamp() OR (SELECT count(*) FROM pj_world_channels w WHERE w.zone_id=c.zone_id
        AND w.channel_id IN (c.donor,c.receiver) AND w.leased_until>clock_timestamp() AND NOT w.draining)<>2
        THEN RAISE SQLSTATE 'PJ032'; END IF;
    UPDATE pj_region_live_cuts SET active_moved=jsonb_array_length(players),receiver_synced=false WHERE zone_id=c.zone_id;
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_issue_cut_logins(pj_region_live_cuts,JSONB) FROM PUBLIC;

CREATE OR REPLACE FUNCTION pj_region_heartbeat(p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    z TEXT := p_req->>'zone';
    ch INT := (p_req->>'channel')::INT;
    worker_id UUID := (p_req->>'worker')::UUID;
    c pj_region_live_cuts%ROWTYPE;
    response JSONB;
    moves JSONB;
    ready BOOLEAN;
BEGIN
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id=z AND active_limit IS NOT NULL
        AND ch IN (donor,receiver) AND (state='PENDING' OR (state='APPLIED' AND expires_at>clock_timestamp())))
        THEN RETURN pj_heartbeat_before_occupied_cut(p_req); END IF;
    PERFORM pg_advisory_xact_lock(hashtextextended('pj_region_layout:' || z,0));
    SELECT * INTO c FROM pj_region_live_cuts WHERE zone_id=z AND active_limit IS NOT NULL AND ch IN (donor,receiver);
    IF NOT FOUND THEN RETURN pj_heartbeat_before_occupied_cut(p_req); END IF;
    ready := c.state='PENDING' AND ch=c.donor AND c.donor_worker=worker_id
        AND p_req->>'live_cut_id'=c.cut_id::TEXT AND p_req->>'live_cut_ack'='READY';
    BEGIN
        IF c.state='PENDING' AND p_req->>'live_cut_id'=c.cut_id::TEXT AND p_req->>'live_cut_ack'='READY'
            AND (p_req->>'occupied_version' IS DISTINCT FROM '1' OR p_req->>'layout_generation' IS DISTINCT FROM
                (CASE WHEN ch=c.donor THEN c.donor_before ELSE c.receiver_before END)->>'layout_generation')
            THEN RAISE SQLSTATE 'PJ032'; END IF;
        IF ready AND NOT c.receiver_ready
            THEN RAISE SQLSTATE 'PJ032'; END IF;
        response := pj_heartbeat_before_occupied_cut(p_req);
        IF response->>'status' IS DISTINCT FROM 'OK' THEN RETURN response; END IF;
        IF ready AND p_req ? 'departures' AND EXISTS (SELECT FROM pj_region_live_cuts
            WHERE zone_id=z AND cut_id=c.cut_id AND state='APPLIED') THEN
            PERFORM pj_issue_cut_logins(c,p_req->'departures');
        END IF;
    EXCEPTION WHEN SQLSTATE 'PJ032' THEN
        response := pj_heartbeat_before_occupied_cut(p_req || '{"live_cut_ack":"REJECT"}');
        UPDATE pj_region_live_cuts SET reason='HANDOFF_FAILED' WHERE zone_id=z AND cut_id=c.cut_id AND state='REJECTED';
        RETURN response;
    END;
    SELECT * INTO c FROM pj_region_live_cuts WHERE zone_id=z;
    IF c.state='PENDING' AND ch=c.donor AND response ? 'live_cut' THEN
        -- Receiver prepares first. A donor must never release a controller
        -- for a receiver without a ready lease or enough reserved headroom.
        IF NOT c.receiver_ready OR p_req->>'occupied_version' IS DISTINCT FROM '1'
            OR p_req->>'layout_generation' IS DISTINCT FROM c.donor_before->>'layout_generation'
            OR c.expires_at<=clock_timestamp()+INTERVAL '3 seconds'
            OR NOT EXISTS (SELECT FROM pj_world_channels w WHERE w.zone_id=z AND w.channel_id=c.receiver
                AND w.incarnation=c.receiver_worker AND w.capacity-w.population>=least(c.active_limit,jsonb_array_length(c.recovery_plan))
                AND w.leased_until>clock_timestamp()+INTERVAL '8 seconds' AND NOT w.draining)
            THEN RETURN response-'live_cut'; END IF;
        RETURN jsonb_set(response,'{live_cut,active_limit}',to_jsonb(c.active_limit));
    END IF;
    IF c.state='APPLIED' AND c.active_moved>0 THEN
        IF ch=c.receiver AND worker_id=c.receiver_worker AND NOT c.receiver_synced
            AND p_req->>'layout_generation'=c.receiver_after->>'layout_generation' THEN
            UPDATE pj_region_live_cuts SET receiver_synced=true WHERE zone_id=z;
        ELSIF ch=c.donor AND worker_id=c.donor_worker AND p_req->>'live_cut_id'=c.cut_id::TEXT THEN
            IF NOT c.receiver_synced AND EXISTS (SELECT FROM pj_world_channels w WHERE w.zone_id=z
                AND w.channel_id=c.receiver AND w.incarnation=c.receiver_worker AND w.leased_until>clock_timestamp()
                AND NOT w.draining AND c.expires_at>clock_timestamp()) THEN
                RETURN response || jsonb_build_object('waiting_cut',c.cut_id);
            END IF;
            SELECT jsonb_agg(jsonb_build_object('id',t.character_id,'epoch',(t.region_epoch-1)::TEXT,
                'ticket',t.ticket,'endpoint',w.endpoint)) INTO moves
            FROM pj_world_login_tickets t JOIN pj_world_channels w USING(zone_id,channel_id,incarnation)
            WHERE t.zone_id=z AND t.channel_id=c.receiver AND t.incarnation=c.receiver_worker AND t.region_cut=c.cut_id
                AND t.expires_at>clock_timestamp()+INTERVAL '2 seconds' AND c.receiver_synced
                AND w.leased_until>clock_timestamp() AND NOT w.draining;
            IF moves IS NOT NULL THEN RETURN response || jsonb_build_object('travel_cut',c.cut_id,'arrivals',moves); END IF;
        END IF;
    END IF;
    RETURN response;
END;
$$;
INSERT INTO pj_schema_migrations(version,description) VALUES(32,'Occupied strip handoff with fenced recovery tickets')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
