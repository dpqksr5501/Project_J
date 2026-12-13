BEGIN;

-- Opt-in server API only. Local Party_N names and dungeon allocations are not
-- global party IDs. Disconnect/travel retains the character's seat and order.
CREATE TABLE IF NOT EXISTS pj_parties (
    party_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    leader_id UUID REFERENCES pj_characters(character_id),
    revision BIGINT NOT NULL DEFAULT 1 CHECK (revision BETWEEN 1 AND 9223372036854775806)
);
CREATE TABLE IF NOT EXISTS pj_party_members (
    character_id UUID PRIMARY KEY REFERENCES pj_characters(character_id),
    party_id UUID NOT NULL REFERENCES pj_parties(party_id),
    joined_revision BIGINT NOT NULL CHECK (joined_revision>0),
    UNIQUE(party_id,joined_revision)
);
CREATE TABLE IF NOT EXISTS pj_party_invites (
    invite_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    party_id UUID NOT NULL REFERENCES pj_parties(party_id),
    invitee UUID NOT NULL REFERENCES pj_characters(character_id),
    expires_at TIMESTAMPTZ NOT NULL DEFAULT (clock_timestamp()+INTERVAL '60 seconds'),
    UNIQUE(party_id,invitee)
);
CREATE INDEX IF NOT EXISTS idx_pj_party_inbox ON pj_party_invites(invitee,expires_at);

-- Same version, leader, member order and deletion semantics as
-- FProject_JSocialGroupSnapshot. A NULL leader is a terminal tombstone.
CREATE OR REPLACE FUNCTION pj_party_snapshot(p_party UUID) RETURNS JSONB LANGUAGE SQL STABLE AS $$
    SELECT jsonb_build_object('version',1,'group_id',p.party_id,'revision',p.revision::TEXT,
        'leader_character_id',p.leader_id,'deleted',p.leader_id IS NULL,
        'members',COALESCE((SELECT jsonb_agg(m.character_id ORDER BY m.joined_revision)
            FROM pj_party_members m WHERE m.party_id=p.party_id),'[]'::JSONB))
    FROM pj_parties p WHERE p.party_id=p_party
$$;

CREATE OR REPLACE FUNCTION pj_party_view(p_actor UUID) RETURNS JSONB LANGUAGE SQL STABLE AS $$
    SELECT jsonb_build_object('group',(SELECT pj_party_snapshot(m.party_id)
        FROM pj_party_members m WHERE m.character_id=p_actor),
        'invites',COALESCE((SELECT jsonb_agg(jsonb_build_object('invite_id',i.invite_id,
            'group_id',i.party_id,'revision',p.revision::TEXT,'leader_character_id',p.leader_id,
            'expires_at',i.expires_at) ORDER BY i.expires_at,i.invite_id)
            FROM pj_party_invites i JOIN pj_parties p USING(party_id)
            WHERE i.invitee=p_actor AND i.expires_at>clock_timestamp()
              AND NOT EXISTS (SELECT 1 FROM pj_social_relations s WHERE s.relation_type='BLOCKED'
                    AND (s.owner_char_id,s.target_char_id) IN ((p_actor,p.leader_id),(p.leader_id,p_actor)))),
            '[]'::JSONB))
$$;

CREATE OR REPLACE FUNCTION pj_party_command(p_key UUID,p_req JSONB) RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    actor UUID := (p_req->>'character_id')::UUID;
    epoch BIGINT := (p_req->>'session_epoch')::BIGINT;
    worker UUID := (p_req->>'worker')::UUID;
    action TEXT := p_req->>'action';
    gid UUID := (p_req->>'group_id')::UUID;
    expected BIGINT := (p_req->>'expected_revision')::BIGINT;
    target UUID := (p_req->>'target')::UUID;
    token UUID := (p_req->>'invite_id')::UUID;
    party pj_parties%ROWTYPE;
    prior JSONB;
    outcome JSONB;
    next_leader UUID;
    other UUID;
BEGIN
    IF actor IS NULL OR worker IS NULL OR COALESCE(epoch,0)<1 OR action IS NULL
        OR action NOT IN ('snapshot','create','invite','accept','leave','kick','transfer')
        OR (action<>'snapshot' AND p_key IS NULL)
        OR (action NOT IN ('snapshot','create') AND (gid IS NULL OR COALESCE(expected,0)<1))
        OR (action IN ('invite','kick','transfer'))<>(target IS NOT NULL) OR target=actor
        OR (action='accept')<>(token IS NOT NULL)
        THEN RETURN '{"status":"INVALID"}'; END IF;

    -- Same receipt lock as other durable commands. Character locks precede
    -- the party and are ordered like pj_set_chat_block. Concurrent accepts
    -- for different parties serialize on the same actor, even before joining.
    IF action<>'snapshot' THEN
        prior := pj_replay_command(p_key,'world_party',p_req);
        -- A leaving leader can promote the next member while that member
        -- waits for the party lock. Allow the FK's KEY SHARE on that member.
        PERFORM 1 FROM pj_characters WHERE character_id IN (actor,target) ORDER BY character_id FOR NO KEY UPDATE;
    END IF;
    SELECT CASE WHEN action='snapshot' THEN pj_party_view(actor) ELSE NULL END INTO outcome
        FROM pj_characters c JOIN pj_accounts a USING(account_id)
        JOIN pj_world_channels w ON w.incarnation=c.chat_worker
        WHERE c.character_id=actor AND c.session_epoch=epoch AND c.chat_epoch=epoch AND c.chat_worker=worker
          AND a.status='ACTIVE' AND NOT w.draining AND w.leased_until>clock_timestamp();
    IF NOT FOUND THEN RETURN '{"status":"STALE_SESSION"}'; END IF;
    IF action='snapshot' THEN RETURN outcome || '{"status":"OK"}'::JSONB; END IF;
    IF prior IS NOT NULL THEN
        IF prior->>'status'<>'REPLAYED' THEN RETURN prior; END IF;
        -- A receipt proves an old transition, never re-install its old roster.
        RETURN pj_party_view(actor) || prior;
    END IF;
    IF action IN ('create','accept') AND EXISTS (SELECT 1 FROM pj_party_members WHERE character_id=actor)
        THEN RETURN pj_party_view(actor) || '{"status":"ALREADY_MEMBER"}'::JSONB; END IF;

    IF action='create' THEN
        INSERT INTO pj_parties(leader_id) VALUES(actor) RETURNING * INTO party;
        gid := party.party_id;
        INSERT INTO pj_party_members VALUES(actor,gid,1);
        DELETE FROM pj_party_invites WHERE invitee=actor;
    ELSE
        SELECT * INTO party FROM pj_parties WHERE party_id=gid FOR UPDATE;
        IF NOT FOUND OR party.leader_id IS NULL THEN RETURN '{"status":"NOT_FOUND"}'; END IF;
        IF action='accept' THEN
            IF NOT EXISTS (SELECT 1 FROM pj_party_invites WHERE party_id=gid AND invite_id=token
                AND invitee=actor AND expires_at>clock_timestamp()) THEN RETURN '{"status":"INVALID_INVITE"}'; END IF;
        ELSIF NOT EXISTS (SELECT 1 FROM pj_party_members WHERE character_id=actor AND party_id=gid)
            OR (action<>'leave' AND party.leader_id<>actor) THEN RETURN '{"status":"DENIED"}';
        END IF;
        IF expected<>party.revision THEN RETURN pj_party_view(actor) || '{"status":"STALE"}'::JSONB; END IF;
        IF party.revision>=9223372036854775806 THEN RETURN '{"status":"EXHAUSTED"}'; END IF;
        IF action IN ('invite','accept') THEN
            other := CASE WHEN action='invite' THEN target ELSE party.leader_id END;
            IF EXISTS (SELECT 1 FROM pj_social_relations s WHERE s.relation_type='BLOCKED'
                AND (s.owner_char_id,s.target_char_id) IN ((actor,other),(other,actor)))
                THEN RETURN '{"status":"DENIED"}'; END IF;
            IF (SELECT count(*) FROM pj_party_members WHERE party_id=gid)>=8 THEN RETURN '{"status":"FULL"}'; END IF;
        END IF;
        IF action='invite' THEN
            IF NOT EXISTS (SELECT 1 FROM pj_characters c JOIN pj_accounts a USING(account_id)
                WHERE c.character_id=target AND a.status='ACTIVE')
                OR EXISTS (SELECT 1 FROM pj_party_members WHERE character_id=target)
                THEN RETURN '{"status":"UNAVAILABLE"}'; END IF;
            -- Expired rows are reclaimed by inbox owner, never by crossing
            -- two parties' inboxes. At most eight rows persist per invitee.
            DELETE FROM pj_party_invites WHERE invitee=target AND expires_at<=clock_timestamp();
            IF EXISTS (SELECT 1 FROM pj_party_invites WHERE party_id=gid AND invitee=target)
                THEN RETURN '{"status":"INVITED"}'; END IF;
            IF (SELECT count(*) FROM pj_party_invites WHERE party_id=gid AND expires_at>clock_timestamp())>=8
                OR (SELECT count(*) FROM pj_party_invites WHERE invitee=target)>=8 THEN RETURN '{"status":"FULL"}'; END IF;
            INSERT INTO pj_party_invites(party_id,invitee) VALUES(gid,target) RETURNING invite_id INTO token;
        ELSE
            next_leader := party.leader_id;
            IF action='accept' THEN
                DELETE FROM pj_party_invites WHERE invitee=actor;
                INSERT INTO pj_party_members VALUES(actor,gid,party.revision+1);
            ELSIF action='transfer' THEN
                IF NOT EXISTS (SELECT 1 FROM pj_party_members WHERE party_id=gid AND character_id=target)
                    THEN RETURN '{"status":"NOT_MEMBER"}'; END IF;
                next_leader := target;
            ELSE
                DELETE FROM pj_party_members WHERE party_id=gid
                    AND character_id=CASE WHEN action='leave' THEN actor ELSE target END;
                IF NOT FOUND THEN RETURN '{"status":"NOT_MEMBER"}'; END IF;
                IF action='leave' AND party.leader_id=actor THEN
                    SELECT character_id INTO next_leader FROM pj_party_members
                        WHERE party_id=gid ORDER BY joined_revision LIMIT 1;
                END IF;
            END IF;
            IF next_leader IS DISTINCT FROM party.leader_id THEN
                DELETE FROM pj_party_invites WHERE party_id=gid;
            END IF;
            UPDATE pj_parties SET revision=revision+1,leader_id=next_leader WHERE party_id=gid RETURNING * INTO party;
        END IF;
    END IF;
    outcome := jsonb_build_object('status','COMMITTED','group_id',gid,'revision',party.revision::TEXT);
    IF action='invite' THEN outcome := outcome || jsonb_build_object('invite_id',token); END IF;
    IF party.leader_id IS NULL THEN outcome := outcome || jsonb_build_object('tombstone',pj_party_snapshot(gid)); END IF;
    INSERT INTO pj_idempotency_receipts(idempotency_key,operation,status_code,response_json,request_json)
        VALUES(p_key,'world_party',200,outcome,p_req);
    RETURN pj_party_view(actor) || outcome;
EXCEPTION WHEN invalid_text_representation OR numeric_value_out_of_range THEN
    RETURN '{"status":"INVALID"}';
END;
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES(25,'Opt-in revisioned party membership and invitations')
    ON CONFLICT(version) DO NOTHING;
COMMIT;
