BEGIN;

-- One bounded decision per map. PENDING does not change committed ownership.
-- APPLYING is visible only inside the committing heartbeat transaction.
CREATE TABLE IF NOT EXISTS pj_region_live_cuts (
    zone_id VARCHAR(64) PRIMARY KEY,
    cut_id UUID NOT NULL,
    donor INT NOT NULL,
    receiver INT NOT NULL,
    donor_worker UUID NOT NULL,
    receiver_worker UUID NOT NULL,
    donor_before JSONB NOT NULL,
    receiver_before JSONB NOT NULL,
    donor_after JSONB NOT NULL,
    receiver_after JSONB NOT NULL,
    donor_ready BOOLEAN NOT NULL DEFAULT FALSE,
    receiver_ready BOOLEAN NOT NULL DEFAULT FALSE,
    expires_at TIMESTAMPTZ NOT NULL,
    state TEXT NOT NULL CHECK (state IN ('PENDING','APPLYING','APPLIED','CANCELLED','EXPIRED','REJECTED')),
    reason TEXT,
    CHECK (donor<>receiver AND donor_worker<>receiver_worker)
);
CREATE INDEX IF NOT EXISTS idx_pj_recovery_channel ON pj_region_sessions(zone_id,channel_id);

-- Keep direct active edits forbidden. Only the two exact transitions recorded
-- under the exclusive map lock may pass the normal overlap and spawn checks.
CREATE OR REPLACE FUNCTION pj_check_region_layout() RETURNS TRIGGER LANGUAGE plpgsql AS $$
DECLARE
    zone TEXT := COALESCE(NEW.zone_id, OLD.zone_id);
BEGIN
    IF TG_OP = 'UPDATE' AND (NEW.zone_id,NEW.channel_id) IS DISTINCT FROM (OLD.zone_id,OLD.channel_id) THEN
        RAISE EXCEPTION 'Remove and reinsert a region to change its identity';
    END IF;
    PERFORM pg_advisory_xact_lock(hashtextextended('pj_region_layout:' || zone,0));
    IF EXISTS (SELECT 1 FROM pj_world_channels WHERE zone_id=zone AND leased_until>clock_timestamp())
        AND NOT (TG_OP='UPDATE' AND EXISTS (
            SELECT FROM pj_region_live_cuts c WHERE c.zone_id=zone AND c.state='APPLYING'
              AND c.donor_ready AND c.receiver_ready
              AND ((to_jsonb(OLD)=c.donor_before AND to_jsonb(NEW)=c.donor_after)
                OR (to_jsonb(OLD)=c.receiver_before AND to_jsonb(NEW)=c.receiver_after)))) THEN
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

CREATE OR REPLACE FUNCTION pj_live_cut_blocker(c pj_region_live_cuts)
RETURNS TEXT LANGUAGE plpgsql AS $$
DECLARE
    retained pj_world_regions%ROWTYPE := jsonb_populate_record(NULL::pj_world_regions,c.donor_after);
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
    -- Includes logged-out recovery points. No reassigning anyone's session
    -- or weakening the ordinary ticket/epoch path during a live cut.
    IF EXISTS (SELECT FROM pj_region_sessions s WHERE s.zone_id=c.zone_id AND s.channel_id=c.donor
        AND NOT pj_region_contains(retained,s.position)) THEN RETURN 'RECOVERY_IN_STRIP'; END IF;
    RETURN NULL;
END;
$$;

-- Explicit operator request. The donor must shrink, both spawns must remain,
-- and the shared edge must span the full width or height of both workers.
CREATE OR REPLACE FUNCTION pj_begin_live_region_cut(p_zone TEXT,p_donor INT,p_receiver INT,p_axis TEXT,p_cut INT,
    p_donor_generation BIGINT,p_receiver_generation BIGINT) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    a pj_world_regions%ROWTYPE;
    b pj_world_regions%ROWTYPE;
    c pj_region_live_cuts%ROWTYPE;
    blocked TEXT;
BEGIN
    IF p_zone IS NULL OR p_zone !~ '^[A-Za-z0-9_]{1,64}$' OR p_donor IS NULL OR p_receiver IS NULL
        OR p_donor=p_receiver OR p_cut IS NULL OR p_axis IS NULL OR p_axis NOT IN ('x','y')
        THEN RETURN '{"status":"INVALID"}'; END IF;
    IF NOT pg_try_advisory_xact_lock(hashtextextended('pj_region_layout:' || p_zone,0))
        THEN RETURN '{"status":"BUSY","reason":"LAYOUT_IN_USE"}'; END IF;
    IF EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id=p_zone AND state='PENDING' AND expires_at>clock_timestamp())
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
    blocked := pj_live_cut_blocker(c);
    IF blocked IS NOT NULL THEN RETURN jsonb_build_object('status','BUSY','reason',blocked); END IF;
    c.donor_ready := false; c.receiver_ready := false; c.state := 'PENDING';
    c.expires_at := clock_timestamp()+INTERVAL '20 seconds';
    DELETE FROM pj_region_live_cuts WHERE zone_id=p_zone;
    INSERT INTO pj_region_live_cuts SELECT c.*;
    RETURN jsonb_build_object('status',c.state,'cut_id',c.cut_id,'expires_at',c.expires_at,
        'donor',c.donor_after,'receiver',c.receiver_after);
END;
$$;

CREATE OR REPLACE FUNCTION pj_cancel_live_region_cut(p_zone TEXT,p_id UUID) RETURNS JSONB LANGUAGE plpgsql AS $$
BEGIN
    PERFORM pg_advisory_xact_lock(hashtextextended('pj_region_layout:' || p_zone,0));
    UPDATE pj_region_live_cuts SET state='CANCELLED',reason='OPERATOR'
        WHERE zone_id=p_zone AND cut_id=p_id AND state='PENDING';
    IF FOUND THEN RETURN '{"status":"CANCELLED"}'; END IF;
    RETURN '{"status":"STALE"}';
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_begin_live_region_cut(TEXT,INT,INT,TEXT,INT,BIGINT,BIGINT) FROM PUBLIC;
REVOKE EXECUTE ON FUNCTION pj_cancel_live_region_cut(TEXT,UUID) FROM PUBLIC;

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
BEGIN
    -- Only participants in a pending operation take the exclusive lock.
    -- Never upgrade a shared lock held by an ordinary heartbeat.
    SELECT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id=z AND state='PENDING'
        AND ch IN (donor,receiver)) INTO pending;
    IF pending THEN
        PERFORM pg_advisory_xact_lock(hashtextextended('pj_region_layout:' || z,0));
        SELECT * INTO c FROM pj_region_live_cuts WHERE zone_id=z AND state='PENDING' AND ch IN (donor,receiver);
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
        ELSIF p_req->>'live_cut_id'=c.cut_id::TEXT THEN
            IF p_req->>'live_cut_ack' IS DISTINCT FROM 'READY' THEN blocked := 'WORKER_REJECTED';
            ELSIF ch=c.donor THEN c.donor_ready := true;
            ELSE c.receiver_ready := true; END IF;
        END IF;
        IF blocked IS NULL AND c.donor_ready AND c.receiver_ready THEN
            blocked := pj_live_cut_blocker(c);
            IF c.expires_at<=clock_timestamp() THEN blocked := 'TIMEOUT'; END IF;
        END IF;
        IF blocked IS NOT NULL THEN
            UPDATE pj_region_live_cuts SET state=CASE WHEN blocked='TIMEOUT' THEN 'EXPIRED' ELSE 'REJECTED' END,
                reason=blocked WHERE zone_id=z;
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
            UPDATE pj_region_live_cuts SET state='APPLIED',
                expires_at=(SELECT max(w.leased_until) FROM pj_world_channels w
                    WHERE w.zone_id=z AND w.channel_id IN (c.donor,c.receiver)) WHERE zone_id=z;
            SELECT * INTO bounds FROM pj_world_regions WHERE zone_id=z AND channel_id=ch;
        ELSE
            UPDATE pj_region_live_cuts SET donor_ready=c.donor_ready,receiver_ready=c.receiver_ready WHERE zone_id=z;
            response := response || jsonb_build_object('live_cut',proposed || jsonb_build_object('id',c.cut_id));
        END IF;
    END IF;
    RETURN response || jsonb_build_object('region',to_jsonb(bounds));
END;
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES(28,'Two-worker live shift of an empty shared edge with ordered acknowledgements')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
