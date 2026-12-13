BEGIN;

-- Opt-in destinations are published in the same expiring frame as their
-- actors. No other reader can use it to authorize an effect or infer identity.
CREATE OR REPLACE FUNCTION pj_region_engagement(p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    z TEXT := p_req->>'zone';
    ch INT := (p_req->>'channel')::INT;
    pvp BOOLEAN := p_req->'pvp' = 'true'::JSONB;
    reply JSONB;
    eligible JSONB;
    sampled TIMESTAMPTZ;
BEGIN
    IF jsonb_typeof(p_req->'actors') IS DISTINCT FROM 'array'
        OR jsonb_typeof(p_req->'pvp') IS DISTINCT FROM 'boolean'
        THEN RETURN '{"status":"INVALID"}'; END IF;
    IF jsonb_array_length(p_req->'actors')>96 THEN RETURN '{"status":"INVALID"}'; END IF;
    -- This bit is server policy, never taken from individual samples.
    SELECT COALESCE(jsonb_agg(v||jsonb_build_object('pvp',pvp) ORDER BY n),'[]'::JSONB)
        INTO eligible FROM jsonb_array_elements(p_req->'actors') WITH ORDINALITY AS a(v,n);
    reply := pj_region_boundary_combat(jsonb_set(p_req,'{actors}',eligible));
    IF reply->>'status' IS DISTINCT FROM 'OK' THEN RETURN reply; END IF;
    reply := reply||'{"engagement_version":1,"rallies":[]}'::JSONB;
    IF NOT pvp OR reply->>'complete' IS DISTINCT FROM 'true' THEN RETURN reply; END IF;
    sampled := clock_timestamp();
    -- Only the higher channel initiates a pre-crossing meeting. Both workers
    -- retain the 031 pair lock for ordinary crossings in either direction.
    WITH home AS MATERIALIZED (
        SELECT * FROM pj_world_regions WHERE zone_id=z AND channel_id=ch
    ), candidates AS MATERIALIZED (
        SELECT r.*,f.actors,f.worker,least(f.expires_at,c.leased_until) AS deadline
        FROM pj_world_regions r JOIN pj_world_channels c USING(zone_id,channel_id)
        JOIN pj_region_boundary_frames f USING(zone_id,channel_id) CROSS JOIN home h
        WHERE r.zone_id=z AND r.channel_id<ch AND f.complete AND f.worker=c.incarnation
          AND f.generation=r.layout_generation AND NOT c.draining AND NOT c.is_dungeon
          AND least(f.expires_at,c.leased_until)>sampled+INTERVAL '100 milliseconds'
          AND NOT EXISTS(SELECT FROM pj_region_live_cuts k WHERE k.zone_id=z AND k.state='PENDING'
              AND r.channel_id IN (k.donor,k.receiver))
          AND (((h.min_x=r.max_x OR h.max_x=r.min_x) AND h.min_y<r.max_y AND h.max_y>r.min_y)
            OR ((h.min_y=r.max_y OR h.max_y=r.min_y) AND h.min_x<r.max_x AND h.max_x>r.min_x))
        ORDER BY r.channel_id LIMIT 8
    ), targets AS MATERIALIZED (
        SELECT c.channel_id,c.deadline,b,m.party_id,
            (b->>'x')::DOUBLE PRECISION AS x,(b->>'y')::DOUBLE PRECISION AS y,(b->>'z')::DOUBLE PRECISION AS height
        FROM candidates c CROSS JOIN LATERAL jsonb_array_elements(pj_boundary_current(z,c.channel_id,c.worker,c.actors)) b
        LEFT JOIN pj_party_members m ON m.character_id=(b->>'id')::UUID
        WHERE b->>'pvp'='true' AND b->>'flags' IN ('0','2')
          AND (b->>'x')::DOUBLE PRECISION>=c.min_x AND (b->>'x')::DOUBLE PRECISION<c.max_x
          AND (b->>'y')::DOUBLE PRECISION>=c.min_y AND (b->>'y')::DOUBLE PRECISION<c.max_y
    ), walkers AS MATERIALIZED (
        SELECT a,m.party_id,(a->>'x')::DOUBLE PRECISION AS x,
            (a->>'y')::DOUBLE PRECISION AS y,(a->>'z')::DOUBLE PRECISION AS height
        FROM jsonb_array_elements(eligible) a LEFT JOIN pj_party_members m ON m.character_id=(a->>'id')::UUID
        CROSS JOIN home h
        WHERE a->>'flags'='0' AND pj_region_contains(h::pj_world_regions,a||'{"yaw":0}'::JSONB)
          AND least((a->>'x')::DOUBLE PRECISION-h.min_x,h.max_x-(a->>'x')::DOUBLE PRECISION,
              (a->>'y')::DOUBLE PRECISION-h.min_y,h.max_y-(a->>'y')::DOUBLE PRECISION)<=250
    ), matches AS (
        -- Membership is unique by character. Resolve it once per actor, then
        -- bound the nearest-neighbor selection to one result per walker.
        SELECT w.a,nearest.b,nearest.deadline,nearest.d2
        FROM walkers w CROSS JOIN LATERAL (
            SELECT t.b,t.deadline,(t.x-w.x)*(t.x-w.x)+(t.y-w.y)*(t.y-w.y)+
                (t.height-w.height)*(t.height-w.height) AS d2
            FROM targets t
            WHERE abs(t.x-w.x)<=750 AND abs(t.y-w.y)<=750 AND abs(t.height-w.height)<=120
              AND (w.party_id IS NULL OR w.party_id IS DISTINCT FROM t.party_id)
            ORDER BY d2,t.channel_id,t.b->>'id' LIMIT 1
        ) nearest
    )
    SELECT COALESCE(jsonb_agg(jsonb_build_object('id',a->>'id','epoch',a->>'epoch',
        'x',b->'x','y',b->'y','z',b->'z','ttl_ms',least(400,floor(extract(epoch FROM deadline-sampled)*1000)::INT)) ORDER BY a->>'id'),
        '[]'::JSONB) INTO eligible FROM matches WHERE d2<=750*750;
    RETURN reply||jsonb_build_object('rallies',eligible);
END;
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES(33,'Server-only boundary encounter rendezvous and session validation')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
