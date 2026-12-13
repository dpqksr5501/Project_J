BEGIN;

-- 025 stays callable by older tools. Explicit negotiation ensures a server
-- cannot start publishing party state against an older Nakama module.
CREATE OR REPLACE FUNCTION pj_party_command_v1(p_key UUID,p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE reply JSONB;
BEGIN
    reply := pj_party_command(p_key,p_req);
    IF reply ? 'group' THEN
        reply := reply || jsonb_build_object('party_version',1,'guild_membership',
            (SELECT membership_id FROM pj_guild_members WHERE character_id=(p_req->>'character_id')::UUID));
    END IF;
    RETURN reply;
END;
$$;

-- A reservation pins the authoritative roster at allocation time. The
-- existing ticket/session protocol still requires everyone on the source
-- worker. No partial or remote-member dungeon dispatch.
CREATE OR REPLACE FUNCTION pj_party_dungeon_allocate(p_instance UUID,p_req JSONB)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    ids UUID[];
    actor UUID := (p_req->>'requester_char_id')::UUID;
    worker UUID := (p_req->>'worker')::UUID;
    gid UUID := (p_req->>'group_id')::UUID;
    expected BIGINT := (p_req->>'expected_revision')::BIGINT;
BEGIN
    IF worker IS NULL OR actor IS NULL OR p_instance IS NULL OR jsonb_typeof(p_req->'members') IS DISTINCT FROM 'object'
        THEN RETURN '{"status":"INVALID"}'; END IF;
    SELECT array_agg(key::UUID ORDER BY key::UUID) INTO ids FROM jsonb_each(p_req->'members');
    IF ids IS NULL OR cardinality(ids)>8 OR NOT actor=ANY(ids) THEN RETURN '{"status":"INVALID"}'; END IF;
    PERFORM pg_advisory_xact_lock(hashtextextended(p_instance::TEXT,1));
    PERFORM 1 FROM pj_characters WHERE character_id=ANY(ids) ORDER BY character_id FOR UPDATE;
    IF NOT EXISTS (SELECT 1 FROM pj_world_channels WHERE incarnation=worker AND NOT draining AND leased_until>clock_timestamp())
        OR (SELECT count(*) FROM pj_characters c JOIN pj_accounts a USING(account_id)
            WHERE c.character_id=ANY(ids) AND c.chat_worker=worker AND a.status='ACTIVE'
              AND c.chat_epoch=c.session_epoch AND c.session_epoch>0
              AND c.session_epoch=(p_req->'members'->(c.character_id::TEXT)->>'session_epoch')::BIGINT)<>cardinality(ids)
        THEN RETURN '{"status":"STALE_SESSION"}'; END IF;
    IF gid IS NULL THEN
        IF cardinality(ids)<>1 OR EXISTS (SELECT 1 FROM pj_party_members WHERE character_id=actor)
            THEN RETURN '{"status":"STALE_PARTY"}'; END IF;
    ELSE
        PERFORM 1 FROM pj_parties WHERE party_id=gid AND leader_id=actor AND revision=expected FOR SHARE;
        IF NOT FOUND OR ids IS DISTINCT FROM
            (SELECT array_agg(character_id ORDER BY character_id) FROM pj_party_members WHERE party_id=gid)
            THEN RETURN '{"status":"STALE_PARTY"}'; END IF;
    END IF;
    RETURN pj_dungeon_allocate(p_instance,p_req);
END;
$$;

ALTER TABLE pj_chat_transit ADD COLUMN IF NOT EXISTS party_id UUID;
ALTER TABLE pj_chat_transit ADD COLUMN IF NOT EXISTS party_revision BIGINT;

CREATE OR REPLACE FUNCTION pj_party_chat_send(worker UUID,actor UUID,epoch BIGINT,gid UUID,expected BIGINT,msg TEXT)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE queued INT;
BEGIN
    IF COALESCE(char_length(msg),0) NOT BETWEEN 1 AND 512 OR NOT EXISTS (
        SELECT 1 FROM pj_characters c JOIN pj_world_channels w ON w.incarnation=c.chat_worker
        WHERE c.character_id=actor AND c.session_epoch=epoch AND c.chat_epoch=epoch AND epoch>0
          AND c.chat_worker=worker AND w.chat_worker=worker AND NOT w.draining
          AND w.chat_until>statement_timestamp() AND w.leased_until>statement_timestamp()
        FOR SHARE OF c) THEN RETURN '{"status":"DENIED"}'; END IF;
    PERFORM 1 FROM pj_parties p WHERE p.party_id=gid AND p.revision=expected FOR SHARE;
    IF NOT FOUND OR NOT EXISTS (SELECT 1 FROM pj_party_members WHERE party_id=gid AND character_id=actor)
        THEN RETURN '{"status":"DENIED"}'; END IF;
    INSERT INTO pj_chat_transit(destination,sender,recipient,recipient_epoch,party_id,party_revision,body)
    SELECT w.incarnation,actor,c.character_id,c.session_epoch,gid,expected,msg
    FROM pj_party_members m JOIN pj_characters c USING(character_id)
        JOIN pj_world_channels w ON w.incarnation=c.chat_worker
    WHERE m.party_id=gid AND c.chat_epoch=c.session_epoch AND w.chat_worker=w.incarnation AND NOT w.draining
      AND w.chat_until>statement_timestamp() AND w.leased_until>statement_timestamp()
      AND NOT EXISTS (SELECT 1 FROM pj_social_relations s WHERE s.owner_char_id=c.character_id
          AND s.target_char_id=actor AND s.relation_type='BLOCKED');
    GET DIAGNOSTICS queued = ROW_COUNT;
    RETURN jsonb_build_object('status','OK','queued',queued);
END;
$$;

CREATE OR REPLACE FUNCTION pj_chat_receive(worker UUID, include_party BOOLEAN)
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
            WHERE destination=worker AND expires_at>poll_time AND (party_id IS NULL OR include_party) ORDER BY seq LIMIT 32 FOR UPDATE SKIP LOCKED)
        RETURNING *
    )
    SELECT jsonb_agg(jsonb_build_object('sender',sender,'recipient',recipient,'epoch',recipient_epoch::TEXT,
        'guild',guild IS NOT NULL,'guild_membership',recipient_membership,
        'party',party_id,'party_revision',party_revision::TEXT,'message',body) ORDER BY seq),
        (SELECT count(*) FROM claimed),
        floor(EXTRACT(EPOCH FROM min(expires_at)-poll_time)*1000)::INT
    INTO messages,claimed_count,min_remaining_ms
    FROM claimed m WHERE recipient IS NULL OR EXISTS (
        SELECT 1 FROM pj_characters c WHERE c.character_id=m.recipient AND c.chat_worker=worker
          AND c.session_epoch=m.recipient_epoch AND c.chat_epoch=c.session_epoch
          AND (m.party_id IS NULL OR EXISTS (
              SELECT 1 FROM pj_parties p JOIN pj_party_members a USING(party_id) JOIN pj_party_members b USING(party_id)
              WHERE p.party_id=m.party_id AND p.revision=m.party_revision
                AND a.character_id=m.sender AND b.character_id=m.recipient))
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

-- Old workers must never render party messages as whispers.
CREATE OR REPLACE FUNCTION pj_chat_receive(worker UUID) RETURNS JSONB LANGUAGE SQL AS $$
    SELECT pj_chat_receive(worker,FALSE)
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES(27,'Worker party snapshots, revision-fenced chat and dungeon admission')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
