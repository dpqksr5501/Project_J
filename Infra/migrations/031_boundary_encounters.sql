BEGIN;

-- Only an unconsumed transfer for the current source epoch may keep an
-- encounter awake between source retirement and destination login. Neither
-- the ticket nor any identity is exposed to NPCs or the client.
CREATE INDEX IF NOT EXISTS idx_pj_region_pending_ticket ON pj_region_sessions(pending_ticket)
    WHERE pending_ticket IS NOT NULL;

CREATE OR REPLACE FUNCTION pj_boundary_arrivals(z TEXT,ch INT,process_id UUID,sampled TIMESTAMPTZ)
RETURNS TABLE(from_channel INT,point JSONB,deadline TIMESTAMPTZ)
LANGUAGE SQL STABLE AS $$
    SELECT s.channel_id,s.pending_position,least(t.expires_at,src.leased_until,dst.leased_until)
    FROM pj_world_login_tickets t JOIN pj_region_sessions s
        ON s.pending_ticket=t.ticket AND s.character_id=t.character_id AND s.zone_id=t.zone_id
    JOIN pj_world_channels src ON src.zone_id=z AND src.channel_id=s.channel_id AND src.incarnation=s.worker
    JOIN pj_world_channels dst ON dst.zone_id=z AND dst.channel_id=ch AND dst.incarnation=process_id
    JOIN pj_world_regions r ON r.zone_id=z AND r.channel_id=ch
    JOIN pj_characters c ON c.character_id=s.character_id AND c.session_epoch=s.session_epoch
    JOIN pj_accounts a ON a.account_id=c.account_id AND a.status='ACTIVE'
    WHERE t.zone_id=z AND t.channel_id=ch AND t.incarnation=process_id AND t.expires_at>sampled
      AND s.channel_id<>ch AND s.transfer_id IS NOT NULL AND s.pending_ticket IS NOT NULL
      AND NOT src.draining AND NOT src.is_dungeon AND src.leased_until>sampled
      AND NOT dst.draining AND NOT dst.is_dungeon AND dst.leased_until>sampled
      AND pj_region_contains(r,s.pending_position)
      AND least((s.pending_position->>'x')::DOUBLE PRECISION-r.min_x,r.max_x-(s.pending_position->>'x')::DOUBLE PRECISION,
                (s.pending_position->>'y')::DOUBLE PRECISION-r.min_y,r.max_y-(s.pending_position->>'y')::DOUBLE PRECISION)<=3000
      AND NOT EXISTS (SELECT FROM pj_region_live_cuts k WHERE k.zone_id=z AND k.state='PENDING'
          AND (ch IN (k.donor,k.receiver) OR s.channel_id IN (k.donor,k.receiver)))
$$;

CREATE OR REPLACE FUNCTION pj_region_boundary_combat(p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    reply JSONB;
    sampled TIMESTAMPTZ;
    arrivals JSONB;
BEGIN
    -- Retains 029's generation check, shared layout lock and ordered frame.
    reply := pj_region_boundary(p_req);
    IF reply->>'status' IS DISTINCT FROM 'OK' THEN RETURN reply; END IF;
    sampled := clock_timestamp();
    SELECT COALESCE(jsonb_agg(jsonb_build_object(
        'x',point->'x','y',point->'y','z',point->'z',
        'ttl_ms',least(800,floor(extract(epoch FROM deadline-sampled)*1000)::INT))),'[]'::JSONB)
        INTO arrivals FROM (
            SELECT point,deadline FROM pj_boundary_arrivals(p_req->>'zone',(p_req->>'channel')::INT,
                (p_req->>'worker')::UUID,sampled)
            WHERE deadline>=sampled+INTERVAL '1 millisecond' ORDER BY deadline LIMIT 64
        ) pending;
    RETURN reply || jsonb_build_object('combat_version',1,'arrivals',arrivals);
END;
$$;

-- Two players crossing at the same point in opposite directions should
-- converge on the first destination, not exchange workers. The losing
-- prepare stays on its safe side. It can retry on cancellation/expiry or
-- after arrival subject to the normal UE combat and session checks.
CREATE OR REPLACE FUNCTION pj_region_transfer_coordinated(p_key UUID,p_req JSONB) RETURNS JSONB
LANGUAGE plpgsql AS $$
DECLARE
    z TEXT := p_req->>'zone';
    ch INT := (p_req->>'channel')::INT;
    process_id UUID := (p_req->>'worker')::UUID;
    dest INT;
    pos JSONB := p_req->'position';
BEGIN
    IF p_req->>'action' IS DISTINCT FROM 'prepare' OR ch IS NULL OR z IS NULL OR process_id IS NULL
        THEN RETURN '{"status":"INVALID"}'; END IF;
    PERFORM pg_advisory_xact_lock_shared(hashtextextended('pj_region_layout:'||z,0));
    SELECT r.channel_id INTO dest FROM pj_world_regions r WHERE r.zone_id=z AND r.channel_id<>ch
        AND pj_region_contains(r,pos);
    IF dest IS NULL THEN RETURN '{"status":"OUTSIDE"}'; END IF;
    IF EXISTS (SELECT FROM pj_region_live_cuts k WHERE k.zone_id=z AND k.state='PENDING'
        AND (ch IN (k.donor,k.receiver) OR dest IN (k.donor,k.receiver))) THEN RETURN '{"status":"FROZEN"}'; END IF;
    -- Pair-local, not a zone-wide write lock. All other transfer checks,
    -- source lease, capacity, FIFO and reservation ownership stay in 023.
    PERFORM pg_advisory_xact_lock(hashtextextended('pj_edge:'||z||':'||least(ch,dest)||':'||greatest(ch,dest),0));
    IF EXISTS (
        SELECT FROM pj_boundary_arrivals(z,ch,process_id,clock_timestamp()) b
        WHERE b.from_channel=dest
          AND power((b.point->>'x')::DOUBLE PRECISION-(pos->>'x')::DOUBLE PRECISION,2)
            + power((b.point->>'y')::DOUBLE PRECISION-(pos->>'y')::DOUBLE PRECISION,2)
            + power((b.point->>'z')::DOUBLE PRECISION-(pos->>'z')::DOUBLE PRECISION,2) <= 750*750
    ) THEN RETURN '{"status":"BUSY","reason":"BOUNDARY_ARRIVAL"}'; END IF;
    RETURN pj_region_transfer(p_key,p_req);
END;
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES(31,'Owner-side field encounter admission and crossing coordination')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
