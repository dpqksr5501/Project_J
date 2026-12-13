BEGIN;

-- Read-only neighbor projection. A frame cannot grant a session, move a
-- checkpoint, allocate a channel, authorize a hit or run a second NPC brain.
-- One replaceable row per region, never a movement event log.
CREATE UNLOGGED TABLE IF NOT EXISTS pj_region_boundary_frames (
    zone_id VARCHAR(64) NOT NULL,
    channel_id INT NOT NULL,
    worker UUID NOT NULL,
    generation BIGINT NOT NULL,
    seq BIGINT NOT NULL CHECK (seq>0),
    expires_at TIMESTAMPTZ NOT NULL,
    complete BOOLEAN NOT NULL,
    actors JSONB NOT NULL,
    PRIMARY KEY(zone_id,channel_id),
    FOREIGN KEY(zone_id,channel_id) REFERENCES pj_world_regions(zone_id,channel_id) ON DELETE CASCADE
);

-- Revalidate remote characters when reading, too. An in-flight frame from the
-- source is no longer public after ticket consumption or session replacement.
CREATE OR REPLACE FUNCTION pj_boundary_current(p_zone TEXT,p_channel INT,p_worker UUID,p_actors JSONB)
RETURNS JSONB LANGUAGE SQL STABLE AS $$
    SELECT COALESCE(jsonb_agg(v ORDER BY n),'[]'::JSONB)
    FROM jsonb_array_elements(p_actors) WITH ORDINALITY AS samples(v,n)
    WHERE (v->>'flags')::INT IN (1,3) OR EXISTS (
        SELECT FROM pj_region_sessions s JOIN pj_characters c USING(character_id) JOIN pj_accounts a USING(account_id)
        WHERE s.character_id=(v->>'id')::UUID AND s.zone_id=p_zone AND s.channel_id=p_channel
          AND s.worker=p_worker AND s.session_epoch=(v->>'epoch')::BIGINT AND c.session_epoch=s.session_epoch
          AND a.status='ACTIVE' AND s.pending_ticket IS NULL)
$$;

CREATE OR REPLACE FUNCTION pj_region_boundary(p_req JSONB)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    z TEXT := p_req->>'zone';
    ch INT := (p_req->>'channel')::INT;
    incarnation_id UUID := (p_req->>'worker')::UUID;
    gen BIGINT := (p_req->>'generation')::BIGINT;
    serial BIGINT := (p_req->>'seq')::BIGINT;
    local_actors JSONB := p_req->'actors';
    home pj_world_regions%ROWTYPE;
    sampled TIMESTAMPTZ;
    admitted JSONB;
    peers JSONB;
    valid_actors JSONB;
    full_frame BOOLEAN;
BEGIN
    IF z IS NULL OR ch IS NULL OR incarnation_id IS NULL OR gen IS NULL OR gen<0 OR COALESCE(serial,0)<1
        OR jsonb_typeof(local_actors) IS DISTINCT FROM 'array'
        OR jsonb_typeof(p_req->'complete') IS DISTINCT FROM 'boolean' THEN RETURN '{"status":"INVALID"}'; END IF;
    IF jsonb_array_length(local_actors)>96 THEN RETURN '{"status":"INVALID"}'; END IF;
    IF NOT pg_try_advisory_xact_lock_shared(hashtextextended('pj_region_layout:'||z,0))
        THEN RETURN '{"status":"BUSY"}'; END IF;
    IF EXISTS (SELECT FROM pj_region_live_cuts k WHERE k.zone_id=z AND k.state='PENDING'
        AND ch IN (k.donor,k.receiver)) THEN RETURN '{"status":"FROZEN"}'; END IF;
    sampled := clock_timestamp();
    SELECT r.* INTO home FROM pj_world_regions r JOIN pj_world_channels c USING(zone_id,channel_id)
        WHERE r.zone_id=z AND r.channel_id=ch AND r.layout_generation=gen AND c.incarnation=incarnation_id
          AND NOT c.is_dungeon AND NOT c.draining AND c.leased_until>sampled+INTERVAL '1 second' FOR SHARE OF c;
    IF NOT FOUND THEN RETURN '{"status":"STALE"}'; END IF;
    IF EXISTS (SELECT FROM jsonb_array_elements(local_actors) v WHERE
        jsonb_typeof(v->'x') IS DISTINCT FROM 'number' OR jsonb_typeof(v->'y') IS DISTINCT FROM 'number'
        OR jsonb_typeof(v->'z') IS DISTINCT FROM 'number' OR COALESCE(v->>'flags','') NOT IN ('0','1','2','3')
        OR abs((v->>'z')::DOUBLE PRECISION)>1e9
        OR (v->>'x')::DOUBLE PRECISION<home.min_x::BIGINT-250 OR (v->>'x')::DOUBLE PRECISION>=home.max_x::BIGINT+250
        OR (v->>'y')::DOUBLE PRECISION<home.min_y::BIGINT-250 OR (v->>'y')::DOUBLE PRECISION>=home.max_y::BIGINT+250
        OR least((v->>'x')::DOUBLE PRECISION-home.min_x,home.max_x-(v->>'x')::DOUBLE PRECISION,
            (v->>'y')::DOUBLE PRECISION-home.min_y,home.max_y-(v->>'y')::DOUBLE PRECISION)>3000
        OR ((v->>'flags')::INT IN (0,2) AND (v->>'id' IS NULL OR COALESCE((v->>'epoch')::BIGINT,0)<1)))
        OR EXISTS (SELECT FROM jsonb_array_elements(local_actors) v WHERE v ? 'id'
            GROUP BY (v->>'id')::UUID HAVING count(*)>1) THEN RETURN '{"status":"INVALID"}'; END IF;
    valid_actors := pj_boundary_current(z,ch,incarnation_id,local_actors);
    full_frame := (p_req->>'complete')::BOOLEAN AND jsonb_array_length(local_actors)=jsonb_array_length(valid_actors);
    INSERT INTO pj_region_boundary_frames AS f(zone_id,channel_id,worker,generation,seq,expires_at,complete,actors)
        VALUES(z,ch,incarnation_id,gen,serial,sampled+INTERVAL '1 second',full_frame,valid_actors)
        ON CONFLICT(zone_id,channel_id) DO UPDATE SET worker=excluded.worker,generation=excluded.generation,
            seq=excluded.seq,expires_at=excluded.expires_at,complete=excluded.complete,actors=excluded.actors
        WHERE f.worker<>excluded.worker OR f.generation<>excluded.generation OR f.seq<excluded.seq;
    IF NOT FOUND THEN RETURN '{"status":"STALE"}'; END IF;
    SELECT COALESCE(jsonb_agg(jsonb_build_object('id',v->>'id','epoch',v->>'epoch')),'[]'::JSONB) INTO admitted
        FROM jsonb_array_elements(valid_actors) v WHERE (v->>'flags')::INT IN (0,2);

    WITH candidates AS MATERIALIZED (
        SELECT r.*,f.complete,f.actors,f.worker,least(c.leased_until,f.expires_at) AS deadline
        FROM pj_world_regions r JOIN pj_world_channels c USING(zone_id,channel_id)
        JOIN pj_region_boundary_frames f USING(zone_id,channel_id)
        WHERE r.zone_id=z AND r.channel_id<>ch AND f.worker=c.incarnation AND f.generation=r.layout_generation
          AND NOT c.draining AND NOT c.is_dungeon AND least(c.leased_until,f.expires_at)>sampled+INTERVAL '100 milliseconds'
          AND NOT EXISTS(SELECT FROM pj_region_live_cuts k WHERE k.zone_id=z AND k.state='PENDING'
              AND r.channel_id IN (k.donor,k.receiver))
          AND (((home.min_x=r.max_x OR home.max_x=r.min_x) AND home.min_y<r.max_y AND home.max_y>r.min_y)
            OR ((home.min_y=r.max_y OR home.max_y=r.min_y) AND home.min_x<r.max_x AND home.max_x>r.min_x))
        ORDER BY r.channel_id LIMIT 8
    ), sanitized AS MATERIALIZED (
        SELECT b.*,pj_boundary_current(z,b.channel_id,b.worker,b.actors) AS current_actors FROM candidates b
    )
    SELECT COALESCE(jsonb_agg(jsonb_build_object('min_x',b.min_x,'min_y',b.min_y,'max_x',b.max_x,'max_y',b.max_y,
        'ttl_ms',floor(extract(epoch FROM b.deadline-sampled)*1000)::INT,
        'complete',b.complete AND jsonb_array_length(b.current_actors)=jsonb_array_length(b.actors),
        'actors',COALESCE((SELECT jsonb_agg(jsonb_build_object('x',a->'x','y',a->'y','z',a->'z','flags',a->'flags'))
            FROM jsonb_array_elements(b.current_actors) a
            WHERE (a->>'x')::DOUBLE PRECISION BETWEEN home.min_x::BIGINT-3000 AND home.max_x::BIGINT+3000
              AND (a->>'y')::DOUBLE PRECISION BETWEEN home.min_y::BIGINT-3000 AND home.max_y::BIGINT+3000),
            '[]'::JSONB)) ORDER BY b.channel_id),'[]'::JSONB)
        INTO peers FROM sanitized b;
    RETURN jsonb_build_object('status','OK','seq',serial::TEXT,'generation',gen::TEXT,
        'accepted',admitted,'peers',peers,'complete',full_frame);
EXCEPTION WHEN invalid_text_representation OR numeric_value_out_of_range THEN
    RETURN '{"status":"INVALID"}';
END;
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES(29,'Short-lived read-only region boundary samples')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
