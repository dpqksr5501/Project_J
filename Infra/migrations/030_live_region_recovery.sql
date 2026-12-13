BEGIN;

-- A probe samples the proposed strip without freezing ordinary region travel.
-- Only one bounded request per map. Nothing is armed by default.
ALTER TABLE pj_region_live_cuts DROP CONSTRAINT IF EXISTS pj_region_live_cuts_state_check;
ALTER TABLE pj_region_live_cuts ADD CONSTRAINT pj_region_live_cuts_state_check
    CHECK (state IN ('PROBING','PENDING','APPLYING','APPLIED','CANCELLED','EXPIRED','REJECTED'));
ALTER TABLE pj_region_live_cuts ADD COLUMN IF NOT EXISTS recovery_limit INT;
ALTER TABLE pj_region_live_cuts ADD COLUMN IF NOT EXISTS recovery_plan JSONB;
ALTER TABLE pj_region_live_cuts ADD COLUMN IF NOT EXISTS recoveries_moved INT;
ALTER TABLE pj_region_live_cuts ADD COLUMN IF NOT EXISTS pressure JSONB;

-- Keep exact and queued login on the same actor lock. Only these individual
-- recovery points must wait while the donor is holding the smaller bounds.
CREATE OR REPLACE FUNCTION pj_lock_admission(p_character UUID,p_zone TEXT)
RETURNS INT LANGUAGE plpgsql AS $$
DECLARE target INT;
BEGIN
    PERFORM pj_lock_region_actor(p_character,p_zone);
    target := pj_region_owner(p_character,p_zone);
    IF target IS NOT NULL AND EXISTS (SELECT FROM pj_region_live_cuts c
        WHERE c.zone_id=p_zone AND c.state='PENDING' AND c.donor=target
          AND c.recovery_plan @> jsonb_build_array(jsonb_build_object('character_id',p_character)))
        THEN RETURN -1; END IF;
    PERFORM pj_lock_login_fifo(p_zone,target);
    RETURN target;
END;
$$;

-- Bind the review to exact character, worker, epoch and checkpoint. Even a
-- movement back to the same coordinate must invalidate the old confirmation.
CREATE OR REPLACE FUNCTION pj_live_recoveries(c pj_region_live_cuts) RETURNS JSONB LANGUAGE plpgsql STABLE AS $$
DECLARE
    retained pj_world_regions%ROWTYPE := jsonb_populate_record(NULL::pj_world_regions,c.donor_after);
    result JSONB;
BEGIN
    SELECT coalesce(jsonb_agg(to_jsonb(q) ORDER BY q.character_id),'[]'::JSONB) INTO result
    FROM (
        SELECT s.character_id,s.worker,s.session_epoch,s.position,s.checkpoint_seq,s.checkpoint_key,s.pending_ticket
        FROM pj_region_sessions s
        WHERE s.zone_id=c.zone_id AND s.channel_id=c.donor
            AND NOT pj_region_contains(retained,s.position)
        LIMIT coalesce(c.recovery_limit,0)+1
    ) q;
    RETURN result;
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_live_recoveries(pj_region_live_cuts) FROM PUBLIC;

CREATE OR REPLACE FUNCTION pj_live_cut_blocker(c pj_region_live_cuts)
RETURNS TEXT LANGUAGE plpgsql AS $$
DECLARE
    actual JSONB;
    origin pj_world_regions%ROWTYPE := jsonb_populate_record(NULL::pj_world_regions,c.donor_before);
    target pj_world_regions%ROWTYPE := jsonb_populate_record(NULL::pj_world_regions,c.receiver_after);
BEGIN
    IF (SELECT count(*) FROM pj_world_channels w WHERE w.zone_id=c.zone_id
        AND w.leased_until>clock_timestamp() AND NOT w.draining AND NOT w.is_dungeon
        AND ((w.channel_id=c.donor AND w.incarnation=c.donor_worker)
          OR (w.channel_id=c.receiver AND w.incarnation=c.receiver_worker)))<>2
        THEN RETURN 'WORKER_CHANGED'; END IF;
    IF (SELECT count(*) FROM pj_world_regions r WHERE r.zone_id=c.zone_id
        AND to_jsonb(r) IN (c.donor_before,c.receiver_before))<>2 THEN RETURN 'LAYOUT_CHANGED'; END IF;
    IF EXISTS (SELECT FROM pj_world_login_tickets t WHERE t.zone_id=c.zone_id AND t.channel_id IN (c.donor,c.receiver)
        AND t.expires_at>clock_timestamp())
        OR EXISTS (SELECT FROM pj_region_sessions s JOIN pj_world_login_tickets t ON t.ticket=s.pending_ticket
            WHERE s.zone_id=c.zone_id AND s.channel_id IN (c.donor,c.receiver) AND t.expires_at>clock_timestamp())
        OR EXISTS (SELECT FROM pj_world_login_queue q WHERE q.zone_id=c.zone_id
        AND q.region_channel IN (c.donor,c.receiver) AND q.expires_at>clock_timestamp()) THEN RETURN 'LIVE_ADMISSION'; END IF;
    IF EXISTS (SELECT FROM pj_dungeon_members m JOIN pj_dungeon_instances i USING(instance_id)
        WHERE m.returned_at IS NULL AND m.return_anchor->>'zone_id'=c.zone_id
          AND m.return_anchor->>'channel_id'=c.donor::TEXT
          AND (i.expires_at>clock_timestamp() OR (m.joined_at IS NOT NULL AND i.cleared_at IS NOT NULL)))
        THEN RETURN 'DUNGEON_RETURN'; END IF;
    -- The proposal builder just scanned under the exclusive layout lock.
    -- Only the later commit requires a second read of the current points.
    actual := CASE WHEN c.state='PENDING' THEN pj_live_recoveries(c) ELSE c.recovery_plan END;
    IF jsonb_array_length(actual)>coalesce(c.recovery_limit,0) THEN RETURN 'RECOVERY_IN_STRIP'; END IF;
    IF actual IS DISTINCT FROM coalesce(c.recovery_plan,'[]'::JSONB) THEN RETURN 'RECOVERY_CHANGED'; END IF;
    IF EXISTS (SELECT FROM jsonb_array_elements(actual) r WHERE NOT pj_region_contains(origin,r->'position')
        OR NOT pj_region_contains(target,r->'position')) THEN RETURN 'INVALID_RECOVERY'; END IF;
    RETURN NULL;
END;
$$;

-- Explicit operator request. The donor must shrink, both spawns must remain,
-- and the shared edge must span the full width or height of both workers.
CREATE OR REPLACE FUNCTION pj_request_live_region_cut(p_zone TEXT,p_donor INT,p_receiver INT,p_axis TEXT,p_cut INT,
    p_donor_generation BIGINT,p_receiver_generation BIGINT,p_recovery_limit INT,p_pressure JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    a pj_world_regions%ROWTYPE;
    b pj_world_regions%ROWTYPE;
    c pj_region_live_cuts%ROWTYPE;
    blocked TEXT;
BEGIN
    IF p_recovery_limit IS NULL OR p_recovery_limit NOT BETWEEN 0 AND 64 THEN RETURN '{"status":"INVALID"}'; END IF;
    IF p_zone IS NULL OR p_zone !~ '^[A-Za-z0-9_]{1,64}$' OR p_donor IS NULL OR p_receiver IS NULL
        OR p_donor=p_receiver OR p_cut IS NULL OR p_axis IS NULL OR p_axis NOT IN ('x','y')
        THEN RETURN '{"status":"INVALID"}'; END IF;
    IF NOT pg_try_advisory_xact_lock(hashtextextended('pj_region_layout:' || p_zone,0))
        THEN RETURN '{"status":"BUSY","reason":"LAYOUT_IN_USE"}'; END IF;
    IF EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id=p_zone AND state IN ('PROBING','PENDING') AND expires_at>clock_timestamp())
        THEN RETURN '{"status":"BUSY","reason":"PENDING"}'; END IF;
    SELECT * INTO a FROM pj_world_regions WHERE zone_id=p_zone AND channel_id=p_donor;
    SELECT * INTO b FROM pj_world_regions WHERE zone_id=p_zone AND channel_id=p_receiver;
    IF a.channel_id IS NULL OR b.channel_id IS NULL OR a.layout_generation IS DISTINCT FROM p_donor_generation
        OR b.layout_generation IS DISTINCT FROM p_receiver_generation THEN RETURN '{"status":"STALE"}'; END IF;
    -- Allow every lease issued under the previous layout to be refreshed or
    -- lapse before a second edit. A slow peer cannot miss two successive cuts.
    IF EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id=p_zone AND state='APPLIED' AND expires_at>clock_timestamp())
        THEN RETURN '{"status":"BUSY","reason":"LEASE_COOLDOWN"}'; END IF;
    c.zone_id := p_zone; c.cut_id := gen_random_uuid(); c.donor := p_donor; c.receiver := p_receiver;
    c.donor_before := to_jsonb(a); c.receiver_before := to_jsonb(b);
    IF p_axis='x' AND a.min_y=b.min_y AND a.max_y=b.max_y AND p_cut>a.min_x AND p_cut<a.max_x THEN
        IF a.max_x=b.min_x AND a.spawn_x<p_cut THEN a.max_x:=p_cut; b.min_x:=p_cut;
        ELSIF a.min_x=b.max_x AND a.spawn_x>=p_cut THEN a.min_x:=p_cut; b.max_x:=p_cut;
        ELSE RETURN '{"status":"INVALID"}'; END IF;
    ELSIF p_axis='y' AND a.min_x=b.min_x AND a.max_x=b.max_x AND p_cut>a.min_y AND p_cut<a.max_y THEN
        IF a.max_y=b.min_y AND a.spawn_y<p_cut THEN a.max_y:=p_cut; b.min_y:=p_cut;
        ELSIF a.min_y=b.max_y AND a.spawn_y>=p_cut THEN a.min_y:=p_cut; b.max_y:=p_cut;
        ELSE RETURN '{"status":"INVALID"}'; END IF;
    ELSE RETURN '{"status":"INVALID"}'; END IF;
    a.layout_generation := a.layout_generation+1;
    b.layout_generation := b.layout_generation+1;
    c.donor_after := to_jsonb(a); c.receiver_after := to_jsonb(b);
    SELECT incarnation INTO c.donor_worker FROM pj_world_channels WHERE zone_id=p_zone AND channel_id=p_donor;
    SELECT incarnation INTO c.receiver_worker FROM pj_world_channels WHERE zone_id=p_zone AND channel_id=p_receiver;
    IF c.donor_worker=c.receiver_worker THEN RETURN '{"status":"INVALID"}'; END IF;
    c.recovery_limit := p_recovery_limit;
    c.recovery_plan := pj_live_recoveries(c);
    c.pressure := p_pressure;
    blocked := pj_live_cut_blocker(c);
    -- A monitored strip may still be occupied or in the middle of ordinary travel.
    IF c.pressure IS NOT NULL AND blocked IN ('RECOVERY_IN_STRIP','LIVE_ADMISSION') THEN blocked := NULL; END IF;
    IF blocked IS NOT NULL THEN RETURN jsonb_build_object('status','BUSY','reason',blocked); END IF;
    c.donor_ready := false; c.receiver_ready := false; c.state := 'PENDING';
    c.expires_at := clock_timestamp()+INTERVAL '20 seconds';
    IF c.pressure IS NOT NULL THEN
        c.state := 'PROBING';
        c.expires_at := clock_timestamp()+make_interval(secs=>(c.pressure->>'seconds')::INT);
        c.recovery_plan := NULL;
    END IF;
    DELETE FROM pj_region_live_cuts WHERE zone_id=p_zone;
    INSERT INTO pj_region_live_cuts SELECT c.*;
    RETURN jsonb_build_object('status',c.state,'cut_id',c.cut_id,'expires_at',c.expires_at,
        'donor',c.donor_after,'receiver',c.receiver_after);
END;
$$;

CREATE OR REPLACE FUNCTION pj_cancel_live_region_cut(p_zone TEXT,p_id UUID) RETURNS JSONB LANGUAGE plpgsql AS $$
BEGIN
    PERFORM pg_advisory_xact_lock(hashtextextended('pj_region_layout:' || p_zone,0));
    UPDATE pj_region_live_cuts SET state='CANCELLED',reason='OPERATOR',recovery_plan=NULL
        WHERE zone_id=p_zone AND cut_id=p_id AND state IN ('PROBING','PENDING');
    IF FOUND THEN RETURN '{"status":"CANCELLED"}'; END IF;
    RETURN '{"status":"STALE"}';
END;
$$;
CREATE OR REPLACE FUNCTION pj_begin_live_region_cut(p_zone TEXT,p_donor INT,p_receiver INT,p_axis TEXT,p_cut INT,
    p_donor_generation BIGINT,p_receiver_generation BIGINT,p_recovery_limit INT) RETURNS JSONB LANGUAGE sql AS $$
    SELECT pj_request_live_region_cut($1,$2,$3,$4,$5,$6,$7,$8,NULL);
$$;
CREATE OR REPLACE FUNCTION pj_begin_live_region_cut(p_zone TEXT,p_donor INT,p_receiver INT,p_axis TEXT,p_cut INT,
    p_donor_generation BIGINT,p_receiver_generation BIGINT) RETURNS JSONB LANGUAGE sql AS $$
    SELECT pj_begin_live_region_cut($1,$2,$3,$4,$5,$6,$7,0);
$$;
CREATE OR REPLACE FUNCTION pj_arm_live_region_cut(p_zone TEXT,p_donor INT,p_receiver INT,p_axis TEXT,p_cut INT,
    p_donor_generation BIGINT,p_receiver_generation BIGINT,p_recovery_limit INT,
    p_threshold_us INT,p_gap_us INT,p_seconds INT) RETURNS JSONB LANGUAGE plpgsql AS $$
BEGIN
    IF coalesce(p_threshold_us,0) NOT BETWEEN 1 AND 60000000 OR coalesce(p_gap_us,0) NOT BETWEEN 1 AND p_threshold_us
        OR coalesce(p_seconds,0) NOT BETWEEN 30 AND 900 THEN RETURN '{"status":"INVALID"}'; END IF;
    RETURN pj_request_live_region_cut(p_zone,p_donor,p_receiver,p_axis,p_cut,p_donor_generation,p_receiver_generation,
        p_recovery_limit,jsonb_build_object('threshold_us',p_threshold_us,'gap_us',p_gap_us,'seconds',p_seconds,'streak',0));
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_request_live_region_cut(TEXT,INT,INT,TEXT,INT,BIGINT,BIGINT,INT,JSONB) FROM PUBLIC;
REVOKE EXECUTE ON FUNCTION pj_arm_live_region_cut(TEXT,INT,INT,TEXT,INT,BIGINT,BIGINT,INT,INT,INT,INT) FROM PUBLIC;
REVOKE EXECUTE ON FUNCTION pj_begin_live_region_cut(TEXT,INT,INT,TEXT,INT,BIGINT,BIGINT,INT) FROM PUBLIC;
REVOKE EXECUTE ON FUNCTION pj_begin_live_region_cut(TEXT,INT,INT,TEXT,INT,BIGINT,BIGINT) FROM PUBLIC;
REVOKE EXECUTE ON FUNCTION pj_cancel_live_region_cut(TEXT,UUID) FROM PUBLIC;


-- Consume independent governor windows from both sides. A blocked strip stays
-- playable and can empty by normal travel or logout. No lease is preempted.
CREATE OR REPLACE FUNCTION pj_observe_live_cut(c pj_region_live_cuts,ch INT,req JSONB)
RETURNS pj_region_live_cuts LANGUAGE plpgsql AS $$
DECLARE
    p JSONB := c.pressure;
    side TEXT := CASE WHEN ch=c.donor THEN 'donor' ELSE 'receiver' END;
    samples BIGINT := (req->>'probe_samples')::BIGINT;
    cost INT := (req->>'probe_p95_us')::INT;
    now_ms BIGINT := floor(extract(epoch FROM clock_timestamp())*1000)::BIGINT;
    streak INT := (p->>'streak')::INT;
    blocked TEXT;
BEGIN
    IF req->>'probe_id' IS DISTINCT FROM c.cut_id::TEXT OR coalesce(cost,0) NOT BETWEEN 1 AND 60000000
        OR coalesce(samples,0)-coalesce((p->side->>'samples')::BIGINT,0)<128 THEN RETURN c; END IF;
    IF now_ms-coalesce((p->side->>'time_ms')::BIGINT,0)>12000 THEN streak := 0; END IF;
    p := p || jsonb_build_object(side,jsonb_build_object('samples',samples,'time_ms',now_ms,'p95_us',cost,
        'clear',coalesce((req->>'probe_clear')::BOOLEAN,false),'fresh',true));
    IF p#>>'{donor,fresh}'='true' AND p#>>'{receiver,fresh}'='true' THEN
        IF now_ms-least((p#>>'{donor,time_ms}')::BIGINT,(p#>>'{receiver,time_ms}')::BIGINT)<=12000
            AND p#>>'{donor,clear}'='true' AND p#>>'{receiver,clear}'='true'
            AND (p#>>'{donor,p95_us}')::INT>=(p->>'threshold_us')::INT
            AND (p#>>'{receiver,p95_us}')::INT<(p->>'threshold_us')::INT
            AND (p#>>'{donor,p95_us}')::INT-(p#>>'{receiver,p95_us}')::INT>=(p->>'gap_us')::INT
            THEN streak := streak+1;
        ELSE streak := 0; END IF;
        p := jsonb_set(jsonb_set(p,'{donor,fresh}','false'),'{receiver,fresh}','false');
        IF streak>=3 THEN
            c.recovery_plan := pj_live_recoveries(c);
            blocked := pj_live_cut_blocker(c);
            IF blocked IS NULL AND c.expires_at>clock_timestamp() THEN
                c.state := 'PENDING';
                c.expires_at := clock_timestamp()+INTERVAL '20 seconds';
                c.reason := NULL;
            ELSE
                c.recovery_plan := NULL; streak := 0; c.reason := blocked;
            END IF;
        END IF;
    END IF;
    c.pressure := p || jsonb_build_object('streak',streak);
    RETURN c;
END;
$$;

CREATE OR REPLACE FUNCTION pj_region_heartbeat(p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    bounds pj_world_regions%ROWTYPE;
    response JSONB;
    z TEXT := p_req->>'zone';
    ch INT := (p_req->>'channel')::INT;
    pending BOOLEAN;
    c pj_region_live_cuts%ROWTYPE;
    blocked TEXT;
    proposed JSONB;
    expected UUID;
    moved INT;
BEGIN
    -- Only participants in a pending operation take the exclusive lock.
    -- Never upgrade a shared lock held by an ordinary heartbeat.
    SELECT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id=z AND state IN ('PROBING','PENDING')
        AND ch IN (donor,receiver)) INTO pending;
    IF pending THEN
        PERFORM pg_advisory_xact_lock(hashtextextended('pj_region_layout:' || z,0));
        SELECT * INTO c FROM pj_region_live_cuts WHERE zone_id=z AND state IN ('PROBING','PENDING') AND ch IN (donor,receiver);
        pending := FOUND;
        IF pending AND EXISTS (SELECT FROM pj_world_channels w WHERE w.zone_id=z
            AND w.channel_id IN (c.donor,c.receiver) AND w.leased_until<=clock_timestamp())
            THEN blocked := 'LEASE_EXPIRED'; END IF;
    ELSE
        PERFORM pg_advisory_xact_lock_shared(hashtextextended('pj_region_layout:' || z,0));
    END IF;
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
    IF response->>'status' IS DISTINCT FROM 'OK' THEN RETURN response; END IF;
    IF pending THEN
        expected := CASE WHEN ch=c.donor THEN c.donor_worker ELSE c.receiver_worker END;
        proposed := CASE WHEN ch=c.donor THEN c.donor_after ELSE c.receiver_after END;
        IF c.expires_at<=clock_timestamp() THEN blocked := 'TIMEOUT';
        ELSIF p_req->>'live_cut_version' IS DISTINCT FROM '1' OR COALESCE((p_req->>'population_seq')::BIGINT,0)<1
            THEN blocked := 'UNSUPPORTED';
        ELSIF expected IS DISTINCT FROM (p_req->>'worker')::UUID OR (p_req->>'draining')::BOOLEAN
            THEN blocked := 'WORKER_CHANGED';
        ELSIF c.state='PROBING' AND blocked IS NULL THEN
            c := pj_observe_live_cut(c,ch,p_req);
            UPDATE pj_region_live_cuts SET state=c.state,expires_at=c.expires_at,
                pressure=c.pressure,recovery_plan=c.recovery_plan,reason=c.reason WHERE zone_id=z;
            IF c.state='PROBING' THEN
                RETURN response || jsonb_build_object('region',to_jsonb(bounds),
                    'live_probe',proposed || jsonb_build_object('id',c.cut_id));
            END IF;
        ELSIF p_req->>'live_cut_id'=c.cut_id::TEXT THEN
            IF p_req->>'live_cut_ack' IS DISTINCT FROM 'READY' THEN blocked := 'WORKER_REJECTED';
            ELSIF ch=c.donor AND coalesce((p_req->>'released_recoveries')::INT,0)<>jsonb_array_length(coalesce(c.recovery_plan,'[]'))
                THEN blocked := 'RECOVERY_NOT_RELEASED';
            ELSIF ch=c.donor THEN c.donor_ready := true;
            ELSE c.receiver_ready := true; END IF;
        END IF;
        IF blocked IS NULL AND c.donor_ready AND c.receiver_ready THEN
            blocked := pj_live_cut_blocker(c);
            IF c.expires_at<=clock_timestamp() THEN blocked := 'TIMEOUT'; END IF;
        END IF;
        IF blocked IS NOT NULL THEN
            UPDATE pj_region_live_cuts SET state=CASE WHEN blocked='TIMEOUT' THEN 'EXPIRED' ELSE 'REJECTED' END,
                reason=blocked,recovery_plan=NULL WHERE zone_id=z;
        ELSIF c.donor_ready AND c.receiver_ready THEN
            UPDATE pj_region_live_cuts SET state='APPLYING',donor_ready=true,receiver_ready=true WHERE zone_id=z;
            -- The donor has already installed the smaller bounds. Shrink it
            -- first here as well so every intermediate row is non-overlapping.
            UPDATE pj_world_regions SET min_x=(c.donor_after->>'min_x')::INT,min_y=(c.donor_after->>'min_y')::INT,
                max_x=(c.donor_after->>'max_x')::INT,max_y=(c.donor_after->>'max_y')::INT,
                layout_generation=layout_generation+1 WHERE zone_id=z AND channel_id=c.donor;
            UPDATE pj_world_regions SET min_x=(c.receiver_after->>'min_x')::INT,min_y=(c.receiver_after->>'min_y')::INT,
                max_x=(c.receiver_after->>'max_x')::INT,max_y=(c.receiver_after->>'max_y')::INT,
                layout_generation=layout_generation+1 WHERE zone_id=z AND channel_id=c.receiver;
            IF jsonb_array_length(c.recovery_plan)>0 THEN
                -- The donor confirmed no local session, pending login or
                -- checkpoint for these exact records. Reconnect still needs
                -- a fresh ticket and epoch. No new writer is installed here.
                UPDATE pj_region_sessions s SET channel_id=c.receiver,worker=NULL,
                    transfer_id=NULL,pending_ticket=NULL,pending_position=NULL
                    FROM jsonb_array_elements(c.recovery_plan) r
                    WHERE s.zone_id=z AND s.channel_id=c.donor AND s.character_id=(r->>'character_id')::UUID
                      AND s.session_epoch=(r->>'session_epoch')::BIGINT AND s.position=r->'position'
                      AND s.worker IS NOT DISTINCT FROM (r->>'worker')::UUID
                      AND s.checkpoint_seq=(r->>'checkpoint_seq')::BIGINT
                      AND s.checkpoint_key IS NOT DISTINCT FROM (r->>'checkpoint_key')::UUID
                      AND s.pending_ticket IS NOT DISTINCT FROM (r->>'pending_ticket')::UUID;
                GET DIAGNOSTICS moved = ROW_COUNT;
                IF moved<>jsonb_array_length(c.recovery_plan) THEN
                    RAISE EXCEPTION 'Recovery changed during live region shift' USING ERRCODE='40001';
                END IF;
            END IF;
            UPDATE pj_region_live_cuts SET state='APPLIED',recoveries_moved=coalesce(moved,0),recovery_plan=NULL,
                expires_at=(SELECT max(w.leased_until) FROM pj_world_channels w
                    WHERE w.zone_id=z AND w.channel_id IN (c.donor,c.receiver)) WHERE zone_id=z;
            SELECT * INTO bounds FROM pj_world_regions WHERE zone_id=z AND channel_id=ch;
        ELSE
            UPDATE pj_region_live_cuts SET donor_ready=c.donor_ready,receiver_ready=c.receiver_ready WHERE zone_id=z;
            IF ch=c.donor AND jsonb_array_length(c.recovery_plan)>0 THEN
                proposed := proposed || jsonb_build_object('recoveries',
                    (SELECT jsonb_agg(r->>'character_id') FROM jsonb_array_elements(c.recovery_plan) r));
            END IF;
            response := response || jsonb_build_object('live_cut',proposed || jsonb_build_object('id',c.cut_id));
        END IF;
    END IF;
    RETURN response || jsonb_build_object('region',to_jsonb(bounds));
END;
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES(30,'Live region recovery reassignment and opt-in governor probe')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
