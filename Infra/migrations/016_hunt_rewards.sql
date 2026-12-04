BEGIN;

-- Serialize against quest claims and other kills on the character row. Apply the
-- captured quest deltas and growth together, including on outbox redelivery.
CREATE OR REPLACE FUNCTION pj_online_hunt(p_key UUID, p_req JSONB)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    actor UUID := (p_req->>'character_id')::UUID;
    epoch BIGINT := (p_req->>'session_epoch')::BIGINT;
    earned TIMESTAMPTZ := to_timestamp((p_req->>'earned_at')::BIGINT);
    gain INT := (p_req->>'xp')::INT;
    cap INT := (p_req->>'cap')::INT;
    old pj_characters%ROWTYPE;
    lvl INT;
    xp_after BIGINT;
    cost BIGINT;
    result JSONB;
BEGIN
    IF p_key IS NULL OR earned IS NULL OR epoch IS NULL OR epoch < 1 OR gain IS NULL OR gain NOT BETWEEN 1 AND 1000000
        OR cap IS NULL OR cap NOT BETWEEN 1 AND 10000 OR jsonb_typeof(p_req->'requirements') IS DISTINCT FROM 'array'
        OR jsonb_typeof(p_req->'changes') IS DISTINCT FROM 'array' OR jsonb_array_length(p_req->'changes') > 128
        OR jsonb_array_length(p_req->'requirements') > 10000 THEN RETURN '{"status":"INVALID"}'; END IF;
    SELECT * INTO old FROM pj_characters WHERE character_id = actor AND session_epoch >= epoch FOR UPDATE;
    IF NOT FOUND THEN RETURN '{"status":"CONFLICT"}'; END IF;
    result := pj_replay_command(p_key, 'online_hunt', p_req);
    IF result IS NOT NULL THEN
        RETURN pj_online_inventory(actor, old.session_epoch) || result || jsonb_build_object('quest_progress_epoch',old.session_epoch::TEXT);
    END IF;
    IF earned < clock_timestamp() - INTERVAL '6 days' OR earned > clock_timestamp() + INTERVAL '5 minutes'
        OR old.level > cap THEN RETURN '{"status":"STALE"}'; END IF;
    IF jsonb_array_length(p_req->'changes') > 0 THEN
        result := pj_online_earned_quest_progress(md5(p_key::TEXT || ':objectives')::UUID,
            jsonb_build_object('character_id', actor, 'session_epoch', epoch::TEXT, 'earned_at', p_req->>'earned_at',
                'kind', 'progress', 'changes', p_req->'changes'));
        IF result->>'status' <> 'COMMITTED' THEN RETURN result; END IF;
    END IF;
    lvl := old.level;
    xp_after := old.xp + gain;
    WHILE lvl < cap LOOP
        cost := COALESCE((p_req->'requirements'->>(lvl - 1))::BIGINT, 100::BIGINT * lvl);
        IF cost < 1 THEN RAISE check_violation; END IF;
        EXIT WHEN xp_after < cost;
        xp_after := xp_after - cost;
        lvl := lvl + 1;
    END LOOP;
    IF lvl = cap THEN xp_after := 0; END IF;
    UPDATE pj_characters SET level = lvl, xp = xp_after, revision = revision + 1, updated_at = NOW()
        WHERE character_id = actor AND (level <> lvl OR xp <> xp_after);
    result := '{"status":"COMMITTED"}';
    INSERT INTO pj_idempotency_receipts(idempotency_key,operation,status_code,response_json,request_json)
        VALUES(p_key,'online_hunt',200,result,p_req);
    RETURN pj_online_inventory(actor, old.session_epoch) || result || jsonb_build_object('quest_progress_epoch',old.session_epoch::TEXT);
EXCEPTION WHEN check_violation OR invalid_text_representation OR numeric_value_out_of_range THEN
    RETURN '{"status":"INVALID"}';
END;
$$;
INSERT INTO pj_schema_migrations(version, description) VALUES (16, 'Ordinary PvE kill credit and experience') ON CONFLICT DO NOTHING;
COMMIT;
