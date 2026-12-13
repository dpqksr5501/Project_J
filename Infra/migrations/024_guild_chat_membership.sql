BEGIN;

-- An admission ID identifies one continuous guild membership, not the
-- character or the guild. Leaving and rejoining the same guild must invalidate
-- queued messages even if both operations have the same joined_at timestamp.
ALTER TABLE pj_guild_members ADD COLUMN IF NOT EXISTS membership_id UUID NOT NULL DEFAULT gen_random_uuid();
ALTER TABLE pj_chat_transit ADD COLUMN IF NOT EXISTS sender_membership UUID;
ALTER TABLE pj_chat_transit ADD COLUMN IF NOT EXISTS recipient_membership UUID;

CREATE OR REPLACE FUNCTION pj_refresh_guild_membership() RETURNS TRIGGER LANGUAGE plpgsql AS $$
BEGIN
    NEW.membership_id := gen_random_uuid();
    RETURN NEW;
END;
$$;
CREATE OR REPLACE TRIGGER pj_refresh_guild_membership
    BEFORE UPDATE OF guild_id,character_id,joined_at ON pj_guild_members
    FOR EACH ROW WHEN ((OLD.guild_id,OLD.character_id,OLD.joined_at)
        IS DISTINCT FROM (NEW.guild_id,NEW.character_id,NEW.joined_at))
    EXECUTE FUNCTION pj_refresh_guild_membership();

CREATE OR REPLACE FUNCTION pj_redeem_world_login_with_social(p_req JSONB) RETURNS JSONB
LANGUAGE plpgsql AS $$
DECLARE reply JSONB;
BEGIN
    reply := pj_redeem_world_login(p_req);
    IF reply->>'status' = 'OK' THEN
        UPDATE pj_characters SET chat_worker=(p_req->>'worker')::UUID, chat_epoch=session_epoch
            WHERE character_id=(reply->>'character')::UUID AND session_epoch=(reply->>'epoch')::BIGINT;
        reply := reply || pj_chat_block_snapshot((reply->>'character')::UUID)
            || '{"commerce_version":1,"market_version":1,"relay_version":1,"guild_relay_version":1}'::JSONB
            || jsonb_build_object('guild_membership',(SELECT membership_id FROM pj_guild_members
                WHERE character_id=(reply->>'character')::UUID));
    END IF;
    RETURN reply;
END;
$$;

CREATE OR REPLACE FUNCTION pj_chat_send(worker UUID, actor UUID, epoch BIGINT, kind TEXT, target UUID, msg TEXT)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE sender_row pj_guild_members%ROWTYPE;
    queued INT;
BEGIN
    IF COALESCE(epoch,0)<1 OR kind IS NULL OR kind NOT IN ('world','whisper','guild','guild_member')
        OR (kind='world') <> (target IS NULL)
        OR COALESCE(char_length(msg),0) NOT BETWEEN 1 AND 512 OR NOT EXISTS (
            SELECT 1 FROM pj_characters c JOIN pj_world_channels w ON w.incarnation=c.chat_worker
            WHERE c.character_id=actor AND c.session_epoch=epoch AND c.chat_epoch=epoch AND c.chat_worker=worker
              AND NOT w.draining AND w.leased_until>statement_timestamp()
              AND w.chat_worker=worker AND w.chat_until>statement_timestamp()
        ) THEN RETURN '{"status":"DENIED"}'; END IF;
    IF kind='world' THEN
        INSERT INTO pj_chat_transit(destination,sender,body)
        SELECT DISTINCT incarnation,actor,msg FROM pj_world_channels
        WHERE incarnation<>worker AND chat_worker=incarnation AND NOT draining
          AND chat_until>statement_timestamp() AND leased_until>statement_timestamp();
    ELSIF kind='whisper' THEN
        INSERT INTO pj_chat_transit(destination,sender,recipient,recipient_epoch,body)
        SELECT w.incarnation,actor,c.character_id,c.session_epoch,msg
        FROM pj_characters c JOIN pj_world_channels w ON w.incarnation=c.chat_worker
        WHERE c.character_id=target AND c.chat_epoch=c.session_epoch AND w.incarnation<>worker
          AND w.chat_worker=w.incarnation AND NOT w.draining
          AND w.chat_until>statement_timestamp() AND w.leased_until>statement_timestamp()
          AND NOT EXISTS (SELECT 1 FROM pj_social_relations s WHERE s.owner_char_id=c.character_id
             AND s.target_char_id=actor AND s.relation_type='BLOCKED');
    ELSE
        -- 022 callers give a guild UUID and already deliver locally. New
        -- workers give the login admission ID and need a single DB-authorized
        -- audience including local peers and the sender's own echo.
        SELECT g.* INTO sender_row FROM pj_guild_members g JOIN pj_characters c USING(character_id)
        WHERE g.character_id=actor AND c.chat_worker=worker AND c.session_epoch=epoch AND c.chat_epoch=epoch
          AND CASE WHEN kind='guild_member' THEN g.membership_id=target ELSE g.guild_id=target END
        FOR SHARE OF c,g;
        IF NOT FOUND THEN RETURN '{"status":"DENIED"}'; END IF;
        INSERT INTO pj_chat_transit(destination,sender,recipient,recipient_epoch,guild,body,
            sender_membership,recipient_membership)
        SELECT w.incarnation,actor,c.character_id,c.session_epoch,g.guild_id,msg,
            sender_row.membership_id,g.membership_id
        FROM pj_guild_members g JOIN pj_characters c ON c.character_id=g.character_id
            JOIN pj_world_channels w ON w.incarnation=c.chat_worker
        WHERE g.guild_id=sender_row.guild_id AND c.chat_epoch=c.session_epoch
          AND (kind='guild_member' OR w.incarnation<>worker)
          AND w.chat_worker=w.incarnation AND NOT w.draining
          AND w.chat_until>statement_timestamp() AND w.leased_until>statement_timestamp()
          AND NOT EXISTS (SELECT 1 FROM pj_social_relations s WHERE s.owner_char_id=c.character_id
             AND s.target_char_id=actor AND s.relation_type='BLOCKED');
    END IF;
    GET DIAGNOSTICS queued = ROW_COUNT;
    RETURN jsonb_build_object('status','OK','queued',queued);
END;
$$;

CREATE OR REPLACE FUNCTION pj_chat_receive(worker UUID)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    messages JSONB;
    expired_count INT;
    claimed_count INT;
    min_remaining_ms INT;
    poll_time TIMESTAMPTZ;
BEGIN
    UPDATE pj_world_channels SET chat_worker=worker, chat_until=clock_timestamp()+INTERVAL '10 seconds'
    WHERE incarnation=worker AND NOT draining AND leased_until>statement_timestamp()
      AND (chat_worker IS DISTINCT FROM worker OR chat_until IS NULL OR chat_until<statement_timestamp()+INTERVAL '5 seconds');
    IF NOT EXISTS (SELECT 1 FROM pj_world_channels WHERE incarnation=worker AND NOT draining
        AND leased_until>statement_timestamp() AND chat_worker=worker AND chat_until>statement_timestamp()) THEN
        RETURN '{"status":"DENIED"}';
    END IF;
    poll_time := clock_timestamp();
    DELETE FROM pj_chat_transit WHERE seq IN (SELECT seq FROM pj_chat_transit WHERE expires_at<=poll_time
        ORDER BY expires_at LIMIT 128 FOR UPDATE SKIP LOCKED);
    GET DIAGNOSTICS expired_count = ROW_COUNT;
    WITH claimed AS (
        DELETE FROM pj_chat_transit WHERE seq IN (SELECT seq FROM pj_chat_transit
            WHERE destination=worker AND expires_at>poll_time ORDER BY seq LIMIT 32 FOR UPDATE SKIP LOCKED)
        RETURNING *
    )
    SELECT jsonb_agg(jsonb_build_object('sender',sender,'recipient',recipient,'epoch',recipient_epoch::TEXT,
        'guild',guild IS NOT NULL,'guild_membership',recipient_membership,'message',body) ORDER BY seq),
        (SELECT count(*) FROM claimed),
        floor(EXTRACT(EPOCH FROM min(expires_at)-poll_time)*1000)::INT
    INTO messages,claimed_count,min_remaining_ms
    FROM claimed m WHERE recipient IS NULL OR EXISTS (
        SELECT 1 FROM pj_characters c WHERE c.character_id=m.recipient AND c.chat_worker=worker
          AND c.session_epoch=m.recipient_epoch AND c.chat_epoch=c.session_epoch
          AND (m.guild IS NULL OR EXISTS (
              SELECT 1 FROM pj_guild_members a JOIN pj_guild_members b USING(guild_id)
              WHERE a.guild_id=m.guild AND a.character_id=m.sender AND b.character_id=m.recipient
                AND a.membership_id=m.sender_membership AND b.membership_id=m.recipient_membership))
          AND NOT EXISTS (SELECT 1 FROM pj_social_relations s WHERE s.owner_char_id=m.recipient
              AND s.target_char_id=m.sender AND s.relation_type='BLOCKED')
    );
    messages := COALESCE(messages,'[]'::JSONB);
    RETURN jsonb_build_object('status','OK','messages',messages,'expired',expired_count,
        'filtered',claimed_count-jsonb_array_length(messages),'min_remaining_ms',min_remaining_ms);
END;
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES(24,'Guild admission IDs and unified local / remote guild chat')
    ON CONFLICT (version) DO NOTHING;
COMMIT;
