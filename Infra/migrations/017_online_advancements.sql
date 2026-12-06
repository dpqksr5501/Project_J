BEGIN;

-- The acquisition order is durable. The current active set is rebuilt by the
-- game server with the same Additive/Replace rules used for local profiles.
ALTER TABLE pj_characters ADD COLUMN IF NOT EXISTS advancement_history TEXT[] NOT NULL DEFAULT '{}'
    CHECK (cardinality(advancement_history) <= 256 AND array_position(advancement_history, NULL) IS NULL);

CREATE OR REPLACE FUNCTION pj_online_inventory(p_character UUID, p_epoch BIGINT)
RETURNS JSONB LANGUAGE sql STABLE AS $$
    SELECT COALESCE((
        SELECT jsonb_build_object('status', 'OK', 'inventory_revision', c.inventory_revision::TEXT,
            'profile_revision', c.revision::TEXT, 'class', c.class_id, 'level', c.level, 'xp', c.xp::TEXT,
            'advancement_history', c.advancement_history,
            'quest_revision', c.quest_revision::TEXT, 'completed_quest_count', c.quest_completion_count, 'quests', COALESCE((
                SELECT jsonb_agg(q.progress_json ORDER BY q.quest_id) FROM pj_quest_states q
                WHERE q.character_id = c.character_id AND q.state = 'ACTIVE'
            ), '[]'::JSONB),
            'completed_travel_quests', COALESCE((SELECT jsonb_agg(travel.quest_id ORDER BY travel.quest_id) FROM (
                SELECT q.quest_id FROM pj_quest_states q WHERE q.character_id = c.character_id AND q.state = 'CLAIMED'
                    AND NOT (q.progress_json ? 'event') AND q.progress_json->'objectives' = '[]'::JSONB
                ORDER BY q.quest_id LIMIT 128
            ) travel), '[]'::JSONB),
            'items', COALESCE((SELECT jsonb_agg(pj_online_item_value(i) ORDER BY i.slot_index, i.item_instance_id)
                FROM pj_inventory_items i WHERE i.owner_character_id = c.character_id AND i.owner_scope = 'CHAR_INV'), '[]'::JSONB),
            'crafting_jobs', COALESCE((SELECT jsonb_agg(j.terms || jsonb_build_object(
                'id', j.job_id, 'due_ticks', j.due_ticks::TEXT, 'escrow', COALESCE((
                    SELECT jsonb_agg(pj_online_item_value(i) ORDER BY i.slot_index, i.item_instance_id)
                    FROM pj_inventory_items i WHERE i.craft_job_id = j.job_id AND i.owner_character_id = c.character_id
                ), '[]'::JSONB)) ORDER BY j.job_id) FROM pj_online_craft_jobs j WHERE j.character_id = c.character_id), '[]'::JSONB))
        FROM pj_characters c WHERE c.character_id = p_character AND c.session_epoch = p_epoch AND p_epoch > 0
    ), jsonb_build_object('status', 'CONFLICT'));
$$;

CREATE OR REPLACE FUNCTION pj_online_advancement(p_key UUID, p_req JSONB)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    actor UUID := (p_req->>'character_id')::UUID;
    epoch BIGINT := (p_req->>'session_epoch')::BIGINT;
    expected BIGINT := (p_req->>'expected_profile_revision')::BIGINT;
    definition TEXT := p_req->>'advancement';
    expected_class TEXT := p_req->>'class';
    character pj_characters%ROWTYPE;
    prior JSONB;
    result JSONB;
BEGIN
    IF p_key IS NULL OR actor IS NULL OR COALESCE(epoch, 0) < 1 OR COALESCE(expected, 0) < 1
        OR jsonb_typeof(p_req->'advancement') IS DISTINCT FROM 'string'
        OR jsonb_typeof(p_req->'class') IS DISTINCT FROM 'string'
        OR length(definition) NOT BETWEEN 1 AND 64 OR lower(definition) = 'none'
        OR length(expected_class) NOT BETWEEN 1 AND 64 OR lower(expected_class) = 'none' THEN
        RETURN '{"status":"INVALID"}';
    END IF;

    -- Use the shared receipt lock order. The authorization check on the
    -- character row also fences receipt replay after login or travel.
    prior := pj_replay_command(p_key, 'online_advancement', p_req);
    SELECT c.* INTO character FROM pj_characters c JOIN pj_accounts a USING (account_id)
        WHERE c.character_id = actor AND c.session_epoch = epoch AND a.status = 'ACTIVE' FOR UPDATE OF c;
    IF NOT FOUND THEN RETURN '{"status":"CONFLICT"}'; END IF;
    IF prior IS NOT NULL THEN
        IF prior->>'status' = 'REPLAYED' THEN RETURN pj_online_inventory(actor, epoch) || prior; END IF;
        RETURN prior;
    END IF;
    IF character.revision <> expected OR lower(character.class_id) <> lower(expected_class)
        OR EXISTS (SELECT 1 FROM unnest(character.advancement_history) AS h(id) WHERE lower(h.id) = lower(definition)) THEN
        RETURN pj_online_inventory(actor, epoch) || '{"status":"STALE"}'::JSONB;
    END IF;
    IF cardinality(character.advancement_history) >= 256 THEN RETURN '{"status":"INVALID"}'; END IF;

    UPDATE pj_characters SET advancement_history = array_append(advancement_history, definition),
        revision = revision + 1, updated_at = NOW()
        WHERE character_id = actor
        RETURNING jsonb_build_object('status', 'COMMITTED', 'committed_profile_revision', revision::TEXT) INTO result;
    INSERT INTO pj_idempotency_receipts(idempotency_key, operation, status_code, response_json, request_json)
        VALUES (p_key, 'online_advancement', 200, result, p_req);
    RETURN pj_online_inventory(actor, epoch) || result;
EXCEPTION WHEN invalid_text_representation OR numeric_value_out_of_range THEN
    RETURN '{"status":"INVALID"}';
END;
$$;

INSERT INTO pj_schema_migrations(version, description)
    VALUES (17, 'Session-fenced online advancement acquisition and profile projection') ON CONFLICT DO NOTHING;
COMMIT;
