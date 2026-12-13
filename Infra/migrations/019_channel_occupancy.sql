BEGIN;

-- Both numbers come from the game thread, never from the client or a wall clock.
-- A controller is already included in GetNumPlayers when it submits a redemption.
ALTER TABLE pj_world_channels ADD COLUMN IF NOT EXISTS population_seq BIGINT NOT NULL DEFAULT 0;
ALTER TABLE pj_world_channels ADD COLUMN IF NOT EXISTS redemption_seq BIGINT NOT NULL DEFAULT 0;
CREATE INDEX IF NOT EXISTS idx_pj_live_reservations
    ON pj_world_login_tickets(zone_id, channel_id, incarnation, expires_at) INCLUDE(character_id);

CREATE OR REPLACE FUNCTION pj_world_channel_heartbeat(p_req JSONB)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    seq BIGINT := COALESCE((p_req->>'population_seq')::BIGINT, 0);
    lease pj_world_channels%ROWTYPE;
BEGIN
    IF seq < 0 THEN RETURN '{"status":"INVALID"}'; END IF;
    INSERT INTO pj_world_channels AS c(zone_id, channel_id, incarnation, endpoint, population, capacity,
        draining, is_dungeon, leased_until, population_seq)
    VALUES (p_req->>'zone', (p_req->>'channel')::INT, (p_req->>'worker')::UUID, p_req->>'endpoint',
        (p_req->>'population')::INT, (p_req->>'capacity')::INT, (p_req->>'draining')::BOOLEAN,
        COALESCE((p_req->>'is_dungeon')::BOOLEAN, FALSE), clock_timestamp() + INTERVAL '30 seconds', seq)
    ON CONFLICT (zone_id, channel_id) DO UPDATE SET incarnation = EXCLUDED.incarnation, endpoint = EXCLUDED.endpoint,
        population = EXCLUDED.population, capacity = EXCLUDED.capacity,
        draining = EXCLUDED.draining OR (c.incarnation = EXCLUDED.incarnation AND c.draining),
        is_dungeon = EXCLUDED.is_dungeon, leased_until = EXCLUDED.leased_until,
        population_seq = seq, redemption_seq = 0
    WHERE (c.incarnation <> EXCLUDED.incarnation AND c.leased_until <= clock_timestamp())
       OR (c.incarnation = EXCLUDED.incarnation AND
          (seq > GREATEST(c.population_seq,c.redemption_seq) OR
           (seq = 0 AND c.population_seq = 0 AND c.redemption_seq = 0)))
    RETURNING * INTO lease;
    IF FOUND THEN RETURN '{"status":"OK"}'; END IF;
    -- A late drain must still close this exact worker, never extend its lease.
    IF (p_req->>'draining')::BOOLEAN THEN
        UPDATE pj_world_channels SET draining = TRUE WHERE zone_id = p_req->>'zone'
          AND channel_id = (p_req->>'channel')::INT AND incarnation = (p_req->>'worker')::UUID;
    END IF;
    RETURN '{"status":"CONFLICT"}';
END;
$$;

CREATE OR REPLACE FUNCTION pj_redeem_world_login(p_req JSONB)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    login pj_world_login_tickets%ROWTYPE;
    player pj_characters%ROWTYPE;
    return_nonce UUID := (p_req->>'return_nonce')::UUID;
    return_expires TIMESTAMPTZ := to_timestamp((p_req->>'return_expires')::DOUBLE PRECISION);
    dungeon_instance UUID := (p_req->>'dungeon_instance')::UUID;
    return_instance UUID := (p_req->>'return_instance')::UUID;
    dungeon_channel BOOLEAN;
    seq BIGINT := COALESCE((p_req->>'population_seq')::BIGINT, 0);
    snapshot_seq BIGINT;
BEGIN
    -- Same lock order as ticket issue. Prevent a gap between reservation and occupancy.
    SELECT c.population_seq INTO snapshot_seq FROM pj_world_channels c
        WHERE c.zone_id = p_req->>'zone' AND c.channel_id = (p_req->>'channel')::INT
        AND c.incarnation = (p_req->>'worker')::UUID FOR UPDATE;
    IF NOT FOUND OR seq < 0 OR (seq = 0 AND snapshot_seq > 0) THEN
        RETURN jsonb_build_object('status', 'CONFLICT', 'reason', 'TICKET_OUTSIDE_LEASE');
    END IF;
    SELECT * INTO login FROM pj_world_login_tickets WHERE ticket = (p_req->>'ticket')::UUID FOR UPDATE;
    IF NOT FOUND THEN RETURN jsonb_build_object('status', 'CONFLICT', 'reason', 'TICKET_NOT_FOUND'); END IF;
    IF login.zone_id IS DISTINCT FROM p_req->>'zone' OR login.channel_id IS DISTINCT FROM (p_req->>'channel')::INT
        OR login.incarnation IS DISTINCT FROM (p_req->>'worker')::UUID OR login.expires_at <= clock_timestamp() THEN
        RETURN jsonb_build_object('status', 'CONFLICT', 'reason', 'TICKET_OUTSIDE_LEASE');
    END IF;
    IF p_req->>'return_character' IS NOT NULL AND (p_req->>'return_character')::UUID <> login.character_id THEN
        RETURN jsonb_build_object('status', 'CONFLICT', 'reason', 'RETURN_CHARACTER_MISMATCH');
    END IF;
    SELECT c.is_dungeon INTO dungeon_channel FROM pj_world_channels c WHERE c.zone_id = login.zone_id AND c.channel_id = login.channel_id
        AND c.incarnation = login.incarnation AND c.leased_until > clock_timestamp() AND NOT c.draining;
    IF NOT FOUND THEN RETURN jsonb_build_object('status', 'CONFLICT', 'reason', 'CHANNEL_INACTIVE'); END IF;
    SELECT c.* INTO player FROM pj_characters c JOIN pj_accounts a USING (account_id)
        WHERE c.character_id = login.character_id AND a.status = 'ACTIVE' FOR UPDATE OF c;
    IF NOT FOUND THEN RETURN jsonb_build_object('status', 'CONFLICT', 'reason', 'ACCOUNT_INACTIVE'); END IF;
    IF dungeon_channel OR dungeon_instance IS NOT NULL THEN
        IF NOT dungeon_channel OR return_nonce IS NOT NULL THEN RETURN jsonb_build_object('status', 'CONFLICT'); END IF;
        UPDATE pj_dungeon_instances i SET started_at = COALESCE(started_at, clock_timestamp())
            FROM pj_dungeon_members m WHERE i.instance_id = dungeon_instance AND m.instance_id = i.instance_id
                AND m.character_id = player.character_id AND m.returned_at IS NULL AND i.worker_incarnation = login.incarnation
                AND i.state = 'READY' AND i.cleared_at IS NULL AND i.expires_at > clock_timestamp()
                AND (i.started_at IS NOT NULL OR i.join_until > clock_timestamp());
        IF NOT FOUND THEN RETURN jsonb_build_object('status', 'CONFLICT', 'reason', 'DUNGEON_ADMISSION_INACTIVE'); END IF;
        UPDATE pj_dungeon_members SET joined_at = COALESCE(joined_at, clock_timestamp())
            WHERE instance_id = dungeon_instance AND character_id = player.character_id;
    END IF;
    IF return_nonce IS NOT NULL THEN
        IF return_expires IS NULL OR return_expires <= clock_timestamp() OR return_expires > clock_timestamp() + INTERVAL '61 seconds' THEN
            RETURN jsonb_build_object('status', 'CONFLICT');
        END IF;
        IF return_instance IS NOT NULL THEN
            PERFORM 1 FROM pj_dungeon_instances i JOIN pj_dungeon_members m USING (instance_id)
                WHERE i.instance_id = return_instance AND i.cleared_at IS NOT NULL AND m.joined_at IS NOT NULL
                AND m.returned_at IS NULL AND m.character_id = player.character_id FOR UPDATE OF i;
            IF NOT FOUND THEN RETURN jsonb_build_object('status', 'CONFLICT', 'reason', 'DUNGEON_NOT_CLEARED'); END IF;
        END IF;
        INSERT INTO pj_return_ticket_consumptions(nonce, expires_at) VALUES (return_nonce, return_expires) ON CONFLICT DO NOTHING;
        IF NOT FOUND THEN RETURN jsonb_build_object('status', 'CONFLICT'); END IF;
        IF return_instance IS NOT NULL THEN
            UPDATE pj_dungeon_members SET returned_at = COALESCE(returned_at, clock_timestamp())
                WHERE instance_id = return_instance AND character_id = player.character_id;
            UPDATE pj_dungeon_instances SET state = 'COMPLETE'
                WHERE instance_id = return_instance AND state = 'READY'
                AND NOT EXISTS (SELECT 1 FROM pj_dungeon_members WHERE instance_id = return_instance AND joined_at IS NOT NULL AND returned_at IS NULL);
        END IF;
        DELETE FROM pj_return_ticket_consumptions WHERE nonce IN (
            SELECT nonce FROM pj_return_ticket_consumptions WHERE expires_at <= clock_timestamp() ORDER BY expires_at LIMIT 64
        );
    END IF;
    DELETE FROM pj_world_login_tickets WHERE ticket = login.ticket;
    -- A later snapshot already counted this controller (or its disconnect).
    -- Two redemptions may arrive out of order. Compare each to the snapshot only.
    IF seq = 0 OR seq > snapshot_seq THEN
        UPDATE pj_world_channels SET population = LEAST(population::BIGINT + 1, 2147483647),
            redemption_seq = GREATEST(redemption_seq, seq)
            WHERE zone_id = login.zone_id AND channel_id = login.channel_id AND incarnation = login.incarnation;
    END IF;
    UPDATE pj_characters SET session_epoch = session_epoch + 1, updated_at = NOW()
        WHERE character_id = player.character_id RETURNING * INTO player;
    RETURN pj_online_inventory(player.character_id, player.session_epoch) || jsonb_build_object('status', 'OK',
        'character', player.character_id, 'account', player.account_id, 'epoch', player.session_epoch::TEXT,
        'class', player.class_id, 'level', player.level, 'xp', player.xp::TEXT);
END;
$$;

INSERT INTO pj_schema_migrations(version, description) VALUES (19, 'Ordered channel occupancy handoff')
    ON CONFLICT (version) DO NOTHING;
COMMIT;
