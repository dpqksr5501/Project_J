BEGIN;

-- A directed, one-use load policy. Ordinary probes remain empty-strip only.
CREATE OR REPLACE FUNCTION pj_arm_occupied_region_cut(z TEXT, donor INT, receiver INT, axis TEXT, edge INT,
    donor_generation BIGINT, receiver_generation BIGINT, recovery_cap INT, active_cap INT,
    threshold_us INT, gap_us INT, duration_s INT) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE armed JSONB;
BEGIN
    IF coalesce(active_cap,0) NOT BETWEEN 1 AND 16 OR active_cap>coalesce(recovery_cap,0)
        THEN RETURN '{"status":"INVALID"}'; END IF;
    armed := pj_arm_live_region_cut(z,donor,receiver,axis,edge,donor_generation,receiver_generation,
        recovery_cap,threshold_us,gap_us,duration_s);
    IF armed->>'status'='PROBING' THEN
        UPDATE pj_region_live_cuts SET active_limit=active_cap
            WHERE zone_id=z AND cut_id=(armed->>'cut_id')::UUID AND state='PROBING';
        armed := armed || jsonb_build_object('active_limit',active_cap);
    END IF;
    RETURN armed;
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_arm_occupied_region_cut(TEXT,INT,INT,TEXT,INT,BIGINT,BIGINT,INT,INT,INT,INT,INT) FROM PUBLIC;

-- One operator-authorized direction and maximum reach. Choose the deepest
-- whole-centimetre strip that fits current budgets. A matching incarnation
-- is only a conservative upper bound for live sessions. UE still validates
-- the actual controllers, encounters and writes in each governor window.
CREATE OR REPLACE FUNCTION pj_arm_population_cut(z TEXT, src INT, dst INT, axis TEXT, reach INT,
    src_gen BIGINT, dst_gen BIGINT, recovery_cap INT, active_cap INT,
    threshold_us INT, gap_us INT, duration_s INT) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    a pj_world_regions%ROWTYPE;
    b pj_world_regions%ROWTYPE;
    source_worker UUID;
    room INT;
    direction INT;
    edge INT;
    selected INT;
    total INT := 0;
    possible INT := 0;
    slot RECORD;
    result JSONB;
BEGIN
    IF z IS NULL OR axis IS NULL OR axis NOT IN ('x','y') OR reach IS NULL OR src=dst
        OR coalesce(recovery_cap,0) NOT BETWEEN 1 AND 64 OR coalesce(active_cap,0) NOT BETWEEN 1 AND 16
        OR active_cap>recovery_cap THEN RETURN '{"status":"INVALID"}'; END IF;
    IF NOT pg_try_advisory_xact_lock(hashtextextended('pj_region_layout:'||z,0))
        THEN RETURN '{"status":"BUSY","reason":"LAYOUT_IN_USE"}'; END IF;
    SELECT * INTO a FROM pj_world_regions WHERE zone_id=z AND channel_id=src;
    SELECT * INTO b FROM pj_world_regions WHERE zone_id=z AND channel_id=dst;
    IF a.channel_id IS NULL OR b.channel_id IS NULL OR a.layout_generation IS DISTINCT FROM src_gen
        OR b.layout_generation IS DISTINCT FROM dst_gen THEN RETURN '{"status":"STALE"}'; END IF;
    IF axis='x' AND a.min_y=b.min_y AND a.max_y=b.max_y THEN
        IF a.max_x=b.min_x AND reach<a.max_x AND reach>a.spawn_x THEN direction:=-1; edge:=a.max_x;
        ELSIF a.min_x=b.max_x AND reach>a.min_x AND reach<=a.spawn_x THEN direction:=1; edge:=a.min_x; END IF;
    ELSIF axis='y' AND a.min_x=b.min_x AND a.max_x=b.max_x THEN
        IF a.max_y=b.min_y AND reach<a.max_y AND reach>a.spawn_y THEN direction:=-1; edge:=a.max_y;
        ELSIF a.min_y=b.max_y AND reach>a.min_y AND reach<=a.spawn_y THEN direction:=1; edge:=a.min_y; END IF;
    END IF;
    IF direction IS NULL THEN RETURN '{"status":"INVALID"}'; END IF;
    SELECT incarnation INTO source_worker FROM pj_world_channels
        WHERE zone_id=z AND channel_id=src AND leased_until>clock_timestamp() AND NOT draining;
    SELECT least(active_cap,capacity-population) INTO room FROM pj_world_channels
        WHERE zone_id=z AND channel_id=dst AND leased_until>clock_timestamp() AND NOT draining;
    IF source_worker IS NULL OR coalesce(room,0)<1 THEN RETURN '{"status":"BUSY","reason":"NO_HEADROOM"}'; END IF;
    selected := reach;
    -- The old and new bounds are half-open. Never round fractional negative
    -- coordinates toward zero or split a line of co-located players by ID.
    FOR slot IN
        SELECT cm,count(*) AS records,count(*) FILTER (WHERE worker=source_worker) AS occupied
        FROM (
            SELECT floor((s.position->>axis)::DOUBLE PRECISION)::INT AS cm,s.worker
            FROM pj_region_sessions s WHERE s.zone_id=z AND s.channel_id=src
                AND (s.position->>axis)::DOUBLE PRECISION >= least(edge,reach)
                AND (s.position->>axis)::DOUBLE PRECISION < greatest(edge,reach)
            ORDER BY (s.position->>axis)::DOUBLE PRECISION * direction
            LIMIT recovery_cap+1
        ) q GROUP BY cm ORDER BY cm::BIGINT * direction
    LOOP
        IF total+slot.records>recovery_cap OR possible+slot.occupied>room THEN
            selected:=slot.cm+CASE WHEN direction=-1 THEN 1 ELSE 0 END;
            EXIT;
        END IF;
        total:=total+slot.records;
        possible:=possible+slot.occupied;
    END LOOP;
    IF possible=0 THEN RETURN '{"status":"BUSY","reason":"NO_FITTING_GROUP"}'; END IF;
    result:=pj_arm_occupied_region_cut(z,src,dst,axis,selected,src_gen,dst_gen,recovery_cap,room,
        threshold_us,gap_us,duration_s);
    IF result->>'status'='PROBING' THEN
        result:=result||jsonb_build_object('edge_cm',selected,'candidate_count',possible,'recovery_count',total);
    END IF;
    RETURN result;
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_arm_population_cut(TEXT,INT,INT,TEXT,INT,BIGINT,BIGINT,INT,INT,INT,INT,INT) FROM PUBLIC;

-- Retain 032's atomic issue, retry and receiver-ack path. Only a monitored,
-- occupied strip needs this additional exchange. Recheck after acquiring
-- the layout lock: another heartbeat may already have advanced the cut.
DO $$
BEGIN
    IF to_regprocedure('pj_heartbeat_before_load_cut(jsonb)') IS NULL THEN
        ALTER FUNCTION pj_region_heartbeat(JSONB) RENAME TO pj_heartbeat_before_load_cut;
    END IF;
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_heartbeat_before_load_cut(JSONB) FROM PUBLIC;

CREATE OR REPLACE FUNCTION pj_region_heartbeat(p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    z TEXT := p_req->>'zone';
    ch INT := (p_req->>'channel')::INT;
    plan pj_region_live_cuts%ROWTYPE;
    response JSONB;
    expected_gen TEXT;
BEGIN
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id=z AND state='PROBING'
        AND active_limit IS NOT NULL AND ch IN (donor,receiver))
        THEN RETURN pj_heartbeat_before_load_cut(p_req); END IF;
    PERFORM pg_advisory_xact_lock(hashtextextended('pj_region_layout:' || z,0));
    SELECT * INTO plan FROM pj_region_live_cuts WHERE zone_id=z AND state='PROBING'
        AND active_limit IS NOT NULL AND ch IN (donor,receiver);
    IF NOT FOUND THEN RETURN pj_heartbeat_before_load_cut(p_req); END IF;
    expected_gen := (CASE WHEN ch=plan.donor THEN plan.donor_before ELSE plan.receiver_before END)->>'layout_generation';
    IF p_req->>'occupied_version' IS DISTINCT FROM '1' OR p_req->>'layout_generation' IS DISTINCT FROM expected_gen THEN
        p_req := p_req || '{"probe_clear":false}'::JSONB;
    END IF;
    response := pj_heartbeat_before_load_cut(p_req);
    IF response->>'status' IS DISTINCT FROM 'OK' THEN RETURN response; END IF;
    IF response#>>'{live_probe,id}'=plan.cut_id::TEXT AND ch=plan.donor THEN
        RETURN jsonb_set(response,'{live_probe,probe_limit}',to_jsonb(plan.active_limit));
    END IF;
    IF response#>>'{live_cut,id}'=plan.cut_id::TEXT THEN
        UPDATE pj_region_live_cuts SET expires_at=clock_timestamp()+INTERVAL '35 seconds'
            WHERE zone_id=z AND state='PENDING' AND cut_id=plan.cut_id;
        -- Promotion may occur on either heartbeat. The first response must
        -- never let the donor retire controllers before receiver preparation.
        IF ch=plan.donor THEN RETURN response-'live_cut'; END IF;
    END IF;
    RETURN response;
END;
$$;
INSERT INTO pj_schema_migrations(version,description) VALUES(35,'Pressure-driven occupied handoff with a non-mutating donor preview')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
