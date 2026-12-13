BEGIN;

-- Deploy before starting microsecond writers. Drain pre-018 outboxes before upgrading:
-- no safe cutoff can be inferred for an epoch already retired before this migration.
-- Existing receipts remain replayable. The worker and database require synchronized UTC.
CREATE TABLE IF NOT EXISTS pj_retired_reward_epochs (
    character_id UUID NOT NULL REFERENCES pj_characters(character_id) ON DELETE CASCADE,
    session_epoch BIGINT NOT NULL,
    retired_at TIMESTAMPTZ NOT NULL,
    PRIMARY KEY (character_id, session_epoch)
);
CREATE INDEX IF NOT EXISTS idx_pj_reward_epoch_expiry ON pj_retired_reward_epochs(retired_at);

-- Both world redemption and session acquisition change this row. Record the OLD
-- epoch while holding the same row lock used for each first-time reward.
CREATE OR REPLACE FUNCTION pj_retire_reward_epoch() RETURNS TRIGGER LANGUAGE plpgsql AS $$
BEGIN
    INSERT INTO pj_retired_reward_epochs(character_id, session_epoch, retired_at)
        VALUES (OLD.character_id, OLD.session_epoch, clock_timestamp());
    -- Bound cleanup work and retain more history than the six-day admission window.
    WITH expired AS (
        SELECT character_id, session_epoch FROM pj_retired_reward_epochs
        WHERE retired_at < statement_timestamp() - INTERVAL '7 days'
        ORDER BY retired_at LIMIT 8 FOR UPDATE SKIP LOCKED
    )
    DELETE FROM pj_retired_reward_epochs r USING expired e
        WHERE r.character_id = e.character_id AND r.session_epoch = e.session_epoch;
    RETURN NEW;
END;
$$;
CREATE OR REPLACE TRIGGER pj_retire_reward_epoch
    AFTER UPDATE OF session_epoch ON pj_characters
    FOR EACH ROW WHEN (OLD.session_epoch > 0 AND NEW.session_epoch <> OLD.session_epoch)
    EXECUTE FUNCTION pj_retire_reward_epoch();

-- Use the captured event time, never the delivery time, for the handoff fence.
-- Legacy Unix seconds are an interval: only a fully pre-handoff second is safe.
-- Do not round a microsecond timestamp through a floating-point Unix timestamp.
CREATE OR REPLACE FUNCTION pj_reward_time_allowed(
    actor UUID, submitted BIGINT, current_epoch BIGINT, stamp BIGINT)
RETURNS BOOLEAN LANGUAGE plpgsql AS $$
DECLARE
    legacy BOOLEAN := stamp BETWEEN 1 AND 9999999999;
    earned_us BIGINT := CASE WHEN legacy THEN stamp * 1000000 ELSE stamp END;
    now_at TIMESTAMPTZ := clock_timestamp();
    cutoff BIGINT;
BEGIN
    IF earned_us IS NULL OR earned_us < (extract(epoch FROM (now_at - INTERVAL '6 days')) * 1000000)::BIGINT
        OR earned_us > (extract(epoch FROM (now_at + INTERVAL '5 minutes')) * 1000000)::BIGINT THEN
        RETURN FALSE;
    END IF;
    IF submitted = current_epoch THEN RETURN TRUE; END IF;
    SELECT (extract(epoch FROM retired_at) * 1000000)::BIGINT INTO cutoff
        FROM pj_retired_reward_epochs WHERE character_id = actor AND session_epoch = submitted;
    RETURN FOUND AND earned_us + CASE WHEN legacy THEN 999999 ELSE 0 END < cutoff;
END;
$$;

-- Call under the character row lock. The parent command owns the receipt and
-- final snapshot. A hunt needs neither a second receipt nor an intermediate
-- inventory, crafting and quest snapshot for its objective changes.
CREATE OR REPLACE FUNCTION pj_apply_locked_quest_deltas(
    actor UUID, completion_count INT, changes JSONB, p_earned BOOLEAN)
RETURNS BOOLEAN LANGUAGE plpgsql AS $$
DECLARE
    quest TEXT;
    row JSONB;
    progress_row JSONB;
    group_row JSONB;
    patch JSONB;
    goals JSONB;
    amount INT;
    changed BOOLEAN := FALSE;
BEGIN
    FOR group_row IN SELECT value FROM jsonb_array_elements(changes)
    LOOP
        row := group_row->'row';
        quest := row->>'id';
        IF COALESCE(length(quest), 0) NOT BETWEEN 1 AND 64 OR jsonb_typeof(row->'objectives') IS DISTINCT FROM 'array'
            OR jsonb_typeof(group_row->'deltas') IS DISTINCT FROM 'array' OR jsonb_array_length(group_row->'deltas') NOT BETWEEN 1 AND (CASE WHEN p_earned THEN 64 ELSE 8 END)
            THEN RAISE check_violation; END IF;
        SELECT progress_json INTO progress_row FROM pj_quest_states WHERE character_id = actor AND quest_id = quest AND state = 'ACTIVE';
        IF NOT FOUND THEN
            -- A queued event must not reopen an already claimed quest.
            IF EXISTS (SELECT 1 FROM pj_quest_states
                WHERE character_id = actor AND quest_id = quest AND state = 'CLAIMED') THEN CONTINUE; END IF;
            IF (SELECT count(*) FROM pj_quest_states WHERE character_id = actor AND state = 'ACTIVE')
                >= LEAST(128, 65536 - completion_count) THEN RAISE check_violation; END IF;
            INSERT INTO pj_quest_states(character_id, quest_id, state, progress_json) VALUES (actor, quest, 'ACTIVE', row);
            progress_row := row;
        ELSIF progress_row->'definition_version' IS DISTINCT FROM row->'definition_version' THEN RAISE check_violation;
        END IF;
        goals := progress_row->'objectives';
        FOR patch IN SELECT value FROM jsonb_array_elements(group_row->'deltas')
        LOOP
            amount := (patch->>'amount')::INT;
            IF amount IS NULL OR amount NOT BETWEEN 1 AND 1000000 THEN RAISE check_violation; END IF;
            IF patch->>'id' = '' THEN
                IF jsonb_array_length(goals) <> 0 OR NOT (progress_row ? 'required') THEN RAISE check_violation; END IF;
                progress_row := jsonb_set(progress_row, '{count}', to_jsonb(LEAST(
                    (progress_row->>'required')::BIGINT, (progress_row->>'count')::BIGINT + amount)));
            ELSE
                IF NOT EXISTS (SELECT 1 FROM jsonb_array_elements(goals) WHERE value->>'id' = patch->>'id')
                    THEN RAISE check_violation; END IF;
                SELECT jsonb_agg(CASE WHEN value->>'id' = patch->>'id' THEN jsonb_set(value, '{count}',
                    to_jsonb(LEAST((value->>'required')::BIGINT, (value->>'count')::BIGINT + amount))) ELSE value END ORDER BY idx)
                    INTO goals FROM jsonb_array_elements(goals) WITH ORDINALITY AS deltas(value, idx);
            END IF;
        END LOOP;
        changed := TRUE;
        UPDATE pj_quest_states SET progress_json = jsonb_set(progress_row, '{objectives}', goals), revision = revision + 1
            WHERE character_id = actor AND quest_id = quest AND state = 'ACTIVE';
    END LOOP;
    RETURN changed;
END;
$$;

CREATE OR REPLACE FUNCTION pj_apply_online_quest_edit(p_key UUID, p_req JSONB, p_earned BOOLEAN)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    actor UUID := (p_req->>'character_id')::UUID;
    epoch BIGINT := (p_req->>'session_epoch')::BIGINT;
    kind TEXT := p_req->>'kind';
    quest TEXT := p_req->>'quest';
    row JSONB := p_req->'row';
    submitted_epoch BIGINT := epoch;
    changed BOOLEAN := FALSE;
    character pj_characters%ROWTYPE;
    reward_level INT;
    reward_xp BIGINT;
    reward_definition_version INT;
    operation TEXT := CASE WHEN p_earned THEN 'online_earned_quest_progress' ELSE 'online_quest_edit' END;
    prior JSONB;
    outcome JSONB := '{"status":"COMMITTED"}';
BEGIN
    IF p_key IS NULL OR kind IS NULL OR kind NOT IN ('accept','track','progress','claim')
        OR (p_earned AND kind <> 'progress')
        OR (kind <> 'progress' AND COALESCE(length(quest), 0) NOT BETWEEN 1 AND 64) THEN
        RETURN jsonb_build_object('status', 'INVALID');
    END IF;
    prior := pj_replay_command(p_key, operation, p_req);
    SELECT * INTO character FROM pj_characters WHERE character_id = actor
        AND submitted_epoch > 0 AND (session_epoch = submitted_epoch OR (p_earned AND session_epoch > submitted_epoch))
        FOR UPDATE;
    IF NOT FOUND THEN RETURN jsonb_build_object('status', 'CONFLICT'); END IF;
    epoch := character.session_epoch;
    IF prior IS NOT NULL THEN RETURN pj_online_inventory(actor, epoch) || prior
        || CASE WHEN p_earned AND prior->>'status' = 'REPLAYED'
            THEN jsonb_build_object('quest_progress_epoch', epoch::TEXT)
            WHEN kind = 'claim' AND prior->>'status' = 'REPLAYED'
            THEN COALESCE(prior->'receipt', '{}'::JSONB) - 'status' ELSE '{}'::JSONB END; END IF;
    IF p_earned AND NOT pj_reward_time_allowed(actor, submitted_epoch, epoch, (p_req->>'earned_at')::BIGINT) THEN
        RETURN jsonb_build_object('status', 'STALE');
    END IF;
    IF kind = 'progress' THEN
        IF jsonb_typeof(p_req->'changes') IS DISTINCT FROM 'array' OR jsonb_array_length(p_req->'changes') NOT BETWEEN 1 AND 128
            THEN RETURN jsonb_build_object('status', 'INVALID'); END IF;
        changed := pj_apply_locked_quest_deltas(actor, character.quest_completion_count, p_req->'changes', p_earned);
    ELSIF kind = 'accept' THEN
        IF jsonb_typeof(row) IS DISTINCT FROM 'object' OR row->>'id' IS DISTINCT FROM quest
            OR jsonb_typeof(row->'objectives') IS DISTINCT FROM 'array' OR octet_length(row::TEXT) > 8192
            OR (SELECT count(*) FROM pj_quest_states WHERE character_id = actor AND state = 'ACTIVE')
                >= LEAST(128, 65536 - character.quest_completion_count) THEN
            RETURN jsonb_build_object('status', 'INVALID');
        END IF;
        INSERT INTO pj_quest_states(character_id, quest_id, state, progress_json) VALUES (actor, quest, 'ACTIVE', row)
            ON CONFLICT DO NOTHING;
    ELSIF kind = 'claim' THEN
        IF EXISTS (SELECT 1 FROM pj_quest_states WHERE character_id = actor AND quest_id = quest AND state = 'CLAIMED') THEN
            RETURN pj_online_inventory(actor, epoch) || jsonb_build_object('status','STALE','completed_quest',quest);
        END IF;
        reward_definition_version := (p_req->>'definition_version')::INT;
        reward_level := (p_req->>'reward_level')::INT;
        reward_xp := (p_req->>'reward_xp')::BIGINT;
        IF COALESCE(reward_definition_version, 0) < 1 OR COALESCE(reward_level, 0) NOT BETWEEN 1 AND 10000
            OR reward_xp IS NULL OR reward_xp < 0 OR jsonb_typeof(p_req->'reward_items') IS DISTINCT FROM 'array'
            OR jsonb_array_length(p_req->'reward_items') > 8 OR COALESCE((p_req->>'expected_profile_revision')::BIGINT, 0) <= 0 THEN
            RETURN jsonb_build_object('status','INVALID');
        END IF;
        IF character.revision IS DISTINCT FROM (p_req->>'expected_profile_revision')::BIGINT THEN
            RETURN pj_online_inventory(actor, epoch) || jsonb_build_object('status','STALE');
        END IF;
        IF reward_level < character.level OR (reward_level = character.level AND reward_xp < character.xp) THEN
            RETURN jsonb_build_object('status','INVALID');
        END IF;
        UPDATE pj_quest_states SET state = 'CLAIMED', revision = revision + 1, updated_at = NOW(),
            completion_no = character.quest_completion_count + 1
            WHERE character_id = actor AND quest_id = quest AND state = 'ACTIVE'
                AND (progress_json->>'definition_version')::INT = reward_definition_version
                AND CASE
                    WHEN jsonb_typeof(progress_json->'objectives') IS DISTINCT FROM 'array' THEN FALSE
                    WHEN jsonb_array_length(progress_json->'objectives') = 0 THEN
                        (progress_json->>'required')::BIGINT > 0
                        AND (progress_json->>'count')::BIGINT = (progress_json->>'required')::BIGINT
                    ELSE NOT EXISTS (SELECT 1 FROM jsonb_array_elements(progress_json->'objectives') AS goal
                        WHERE (goal->>'required') IS NULL OR (goal->>'count') IS NULL
                            OR (goal->>'required')::BIGINT <= 0
                            OR (goal->>'count')::BIGINT <> (goal->>'required')::BIGINT)
                END;
        IF NOT FOUND THEN RETURN pj_online_inventory(actor, epoch) || jsonb_build_object('status','STALE'); END IF;
        PERFORM pj_pack_online_quest_rewards(actor, character.inventory_capacity, p_req->'reward_items');
        UPDATE pj_characters SET level = reward_level, xp = reward_xp, updated_at = NOW(),
            quest_completion_count = quest_completion_count + 1,
            revision = revision + CASE WHEN level <> reward_level OR xp <> reward_xp THEN 1 ELSE 0 END,
            inventory_revision = inventory_revision + CASE WHEN jsonb_array_length(p_req->'reward_items') > 0 THEN 1 ELSE 0 END
            WHERE character_id = actor;
        outcome := outcome || jsonb_build_object('completed_quest',quest);
    ELSE
        IF jsonb_typeof(p_req->'tracked') IS DISTINCT FROM 'boolean' THEN RETURN jsonb_build_object('status','INVALID'); END IF;
        UPDATE pj_quest_states SET progress_json = jsonb_set(progress_json, '{tracked}', p_req->'tracked'), revision = revision + 1
            WHERE character_id = actor AND quest_id = quest AND state = 'ACTIVE';
    END IF;
    IF kind <> 'progress' AND NOT FOUND THEN RETURN pj_online_inventory(actor, epoch) || jsonb_build_object('status','STALE'); END IF;
    IF kind <> 'progress' OR changed THEN
        UPDATE pj_characters SET quest_revision = quest_revision + 1 WHERE character_id = actor;
    END IF;
    INSERT INTO pj_idempotency_receipts(idempotency_key, operation, status_code, response_json, request_json)
        VALUES (p_key, operation, 200, outcome, p_req);
    RETURN pj_online_inventory(actor, epoch) || outcome || CASE WHEN p_earned
        THEN jsonb_build_object('quest_progress_epoch', epoch::TEXT) ELSE '{}'::JSONB END;
EXCEPTION WHEN SQLSTATE 'PJ013' THEN
    RETURN pj_online_inventory(actor, epoch) || jsonb_build_object('status','INVENTORY_FULL');
WHEN check_violation OR unique_violation OR invalid_text_representation OR numeric_value_out_of_range OR datetime_field_overflow THEN
    RETURN jsonb_build_object('status','CONFLICT');
END;
$$;

-- Serialize against quest claims and other kills on the character row. Apply the
-- captured quest deltas and growth together, including on outbox redelivery.
CREATE OR REPLACE FUNCTION pj_online_hunt(p_key UUID, p_req JSONB)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    actor UUID := (p_req->>'character_id')::UUID;
    epoch BIGINT := (p_req->>'session_epoch')::BIGINT;
    earned BIGINT := (p_req->>'earned_at')::BIGINT;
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
    IF NOT pj_reward_time_allowed(actor, epoch, old.session_epoch, earned)
        OR old.level > cap THEN RETURN '{"status":"STALE"}'; END IF;
    IF jsonb_array_length(p_req->'changes') > 0 THEN
        BEGIN
            IF pj_apply_locked_quest_deltas(actor, old.quest_completion_count, p_req->'changes', TRUE) THEN
                UPDATE pj_characters SET quest_revision = quest_revision + 1 WHERE character_id = actor;
            END IF;
        EXCEPTION WHEN check_violation OR unique_violation OR invalid_text_representation
            OR numeric_value_out_of_range OR datetime_field_overflow THEN
            RETURN '{"status":"CONFLICT"}';
        END;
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

INSERT INTO pj_schema_migrations(version, description) VALUES
    (18, 'Fence delayed quest and hunt credits by retired epoch and publish one hunt snapshot')
    ON CONFLICT (version) DO NOTHING;
COMMIT;
