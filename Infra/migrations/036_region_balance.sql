BEGIN;

-- A bounded series of occupied cuts, owned by the current plan. Replacing
-- that plan (including an independent operator action) retires its authority.
-- No background job, separate lease, worker-selected coordinates or client RPC.
ALTER TABLE pj_region_live_cuts ADD COLUMN IF NOT EXISTS balance JSONB;

CREATE OR REPLACE FUNCTION pj_start_region_balance(z TEXT, src INT, dst INT, axis TEXT, reach INT,
    src_gen BIGINT, dst_gen BIGINT, recovery_cap INT, active_cap INT,
    threshold_us INT, gap_us INT, duration_s INT, max_cuts INT) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    r JSONB;
    policy JSONB;
    started_at TIMESTAMPTZ := clock_timestamp();
BEGIN
    IF coalesce(max_cuts,0) NOT BETWEEN 1 AND 8 OR coalesce(duration_s,0) NOT BETWEEN 30 AND 900
        THEN RETURN '{"status":"INVALID"}'; END IF;
    r := pj_arm_population_cut(z,src,dst,axis,reach,src_gen,dst_gen,recovery_cap,active_cap,threshold_us,gap_us,duration_s);
    IF r->>'status' IS DISTINCT FROM 'PROBING' THEN RETURN r; END IF;
    IF max_cuts > 1 AND (r->>'edge_cm')::INT <> reach THEN
        policy := jsonb_build_object('axis',axis,'reach',reach,'recovery',recovery_cap,'active',active_cap,
            'remaining',max_cuts-1,'until',started_at+make_interval(secs=>duration_s));
        UPDATE pj_region_live_cuts SET balance=policy WHERE zone_id=z AND cut_id=(r->>'cut_id')::UUID;
    END IF;
    RETURN r || jsonb_build_object('remaining',coalesce((policy->>'remaining')::INT,0));
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_start_region_balance(TEXT,INT,INT,TEXT,INT,BIGINT,BIGINT,INT,INT,INT,INT,INT,INT) FROM PUBLIC;

-- Stop only future steps. Pending transfers still resolve under 032's
-- receiver-first protocol. Cancelling the current cut is a separate operation.
CREATE OR REPLACE FUNCTION pj_stop_region_balance(z TEXT, expected UUID) RETURNS BOOLEAN LANGUAGE plpgsql AS $$
BEGIN
    PERFORM pg_advisory_xact_lock(hashtextextended('pj_region_layout:'||z,0));
    UPDATE pj_region_live_cuts SET balance=NULL WHERE zone_id=z AND cut_id=expected AND balance IS NOT NULL;
    RETURN FOUND;
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_stop_region_balance(TEXT,UUID) FROM PUBLIC;

DO $$
BEGIN
    IF to_regprocedure('pj_heartbeat_before_region_balance(jsonb)') IS NULL THEN
        ALTER FUNCTION pj_region_heartbeat(JSONB) RENAME TO pj_heartbeat_before_region_balance;
    END IF;
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_heartbeat_before_region_balance(JSONB) FROM PUBLIC;

CREATE OR REPLACE FUNCTION pj_region_heartbeat(p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    z TEXT := p_req->>'zone';
    c pj_region_live_cuts%ROWTYPE;
    seconds_left INT;
    r JSONB;
BEGIN
    -- Only the next normal donor heartbeat after the lease barrier may
    -- request a new probe. Lock layout before channel rows, never after.
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id=z AND balance IS NOT NULL
        AND state='APPLIED' AND donor=(p_req->>'channel')::INT AND expires_at<=clock_timestamp())
        THEN RETURN pj_heartbeat_before_region_balance(p_req); END IF;
    IF NOT pg_try_advisory_xact_lock(hashtextextended('pj_region_layout:'||z,0))
        THEN RETURN pj_heartbeat_before_region_balance(p_req); END IF;
    SELECT * INTO c FROM pj_region_live_cuts WHERE zone_id=z AND state='APPLIED' AND balance IS NOT NULL
        AND donor=(p_req->>'channel')::INT AND expires_at<=clock_timestamp();
    IF NOT FOUND THEN RETURN pj_heartbeat_before_region_balance(p_req); END IF;
    seconds_left:=floor(extract(epoch FROM (c.balance->>'until')::TIMESTAMPTZ-clock_timestamp()))::INT;
    IF seconds_left < 30 OR c.receiver_synced IS NOT TRUE OR coalesce(c.active_moved,0)<1 OR
        NOT EXISTS (SELECT FROM pj_world_channels WHERE zone_id=z AND channel_id=c.donor AND incarnation=c.donor_worker
            AND NOT draining AND leased_until>clock_timestamp()) OR
        NOT EXISTS (SELECT FROM pj_world_channels WHERE zone_id=z AND channel_id=c.receiver AND incarnation=c.receiver_worker
            AND NOT draining AND leased_until>clock_timestamp()) OR
        EXISTS (SELECT FROM pj_world_login_tickets WHERE zone_id=z AND region_cut=c.cut_id) THEN
        UPDATE pj_region_live_cuts SET balance=NULL WHERE zone_id=z AND cut_id=c.cut_id;
    ELSIF p_req->>'region_version'='1' AND p_req->>'live_cut_version'='1'
        AND p_req->>'occupied_version'='1' AND p_req->>'worker'=c.donor_worker::TEXT AND
        p_req->>'layout_generation'=c.donor_after->>'layout_generation' AND p_req->>'draining'='false'
        AND EXISTS (SELECT FROM pj_world_channels WHERE zone_id=z AND channel_id=c.donor
            AND population_seq < (p_req->>'population_seq')::BIGINT) THEN
        r := pj_start_region_balance(z,c.donor,c.receiver,c.balance->>'axis',(c.balance->>'reach')::INT,
            (c.donor_after->>'layout_generation')::BIGINT,(c.receiver_after->>'layout_generation')::BIGINT,
            (c.balance->>'recovery')::INT,(c.balance->>'active')::INT,(c.pressure->>'threshold_us')::INT,
            (c.pressure->>'gap_us')::INT,seconds_left,(c.balance->>'remaining')::INT);
        IF r->>'status'='PROBING' AND (r->>'remaining')::INT > 0 THEN
            -- Preserve the original absolute deadline even if admission had
            -- to wait for a concurrent channel writer.
            UPDATE pj_region_live_cuts SET balance=jsonb_set(balance,'{until}',c.balance->'until')
                WHERE zone_id=z AND cut_id=(r->>'cut_id')::UUID AND balance IS NOT NULL;
        ELSIF r->>'status' IS DISTINCT FROM 'PROBING' THEN
            UPDATE pj_region_live_cuts SET balance=NULL WHERE zone_id=z AND cut_id=c.cut_id;
        END IF;
    END IF;
    RETURN pj_heartbeat_before_region_balance(p_req);
END;
$$;
INSERT INTO pj_schema_migrations(version,description) VALUES(36,'Bounded multi-step occupied region pressure decisions')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
