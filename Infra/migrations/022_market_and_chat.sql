BEGIN;

-- One database is one realm. An incarnation is an ephemeral server, never a
-- stable routing address. A replacement must opt in again on its first poll.
ALTER TABLE pj_characters ADD COLUMN IF NOT EXISTS chat_worker UUID;
ALTER TABLE pj_characters ADD COLUMN IF NOT EXISTS chat_epoch BIGINT;
ALTER TABLE pj_world_channels ADD COLUMN IF NOT EXISTS chat_worker UUID;
ALTER TABLE pj_world_channels ADD COLUMN IF NOT EXISTS chat_until TIMESTAMPTZ;
CREATE INDEX IF NOT EXISTS idx_pj_channel_incarnation ON pj_world_channels(incarnation);

CREATE OR REPLACE FUNCTION pj_redeem_world_login_with_social(p_req JSONB) RETURNS JSONB
LANGUAGE plpgsql AS $$
DECLARE reply JSONB;
BEGIN
    reply := pj_redeem_world_login(p_req);
    IF reply->>'status' = 'OK' THEN
        UPDATE pj_characters SET chat_worker=(p_req->>'worker')::UUID, chat_epoch=session_epoch
            WHERE character_id=(reply->>'character')::UUID AND session_epoch=(reply->>'epoch')::BIGINT;
        reply := reply || pj_chat_block_snapshot((reply->>'character')::UUID)
            || '{"commerce_version":1,"market_version":1,"relay_version":1}'::JSONB;
    END IF;
    RETURN reply;
END;
$$;

-- Live chat is at-most-once and short lived. It must never share replay or
-- retention with economic commands. There is one broadcast per destination
-- worker, not one database message per player in the world.
CREATE UNLOGGED TABLE IF NOT EXISTS pj_chat_transit (
    seq BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    destination UUID NOT NULL,
    sender UUID NOT NULL,
    recipient UUID,
    recipient_epoch BIGINT,
    guild UUID,
    body TEXT NOT NULL CHECK (char_length(body) BETWEEN 1 AND 512),
    expires_at TIMESTAMPTZ NOT NULL DEFAULT (clock_timestamp() + INTERVAL '5 seconds')
);
CREATE INDEX IF NOT EXISTS idx_pj_chat_destination ON pj_chat_transit(destination,seq);
CREATE INDEX IF NOT EXISTS idx_pj_chat_expiry ON pj_chat_transit(expires_at);

CREATE OR REPLACE FUNCTION pj_chat_send(worker UUID, actor UUID, epoch BIGINT, kind TEXT, target UUID, msg TEXT)
RETURNS JSONB LANGUAGE plpgsql AS $$
BEGIN
    IF kind IS NULL OR kind NOT IN ('world','whisper','guild') OR (kind='world') <> (target IS NULL)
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
    ELSE
        -- Only durable guild membership is shared across worlds. In-memory
        -- party/guild names may collide and are never used for remote routing.
        INSERT INTO pj_chat_transit(destination,sender,recipient,recipient_epoch,guild,body)
        SELECT w.incarnation,actor,c.character_id,c.session_epoch,r.gid,msg FROM (
            SELECT target AS member,NULL::UUID AS gid WHERE kind='whisper'
            UNION ALL
            SELECT g.character_id,g.guild_id FROM pj_guild_members a JOIN pj_guild_members g USING(guild_id)
            WHERE kind='guild' AND a.character_id=actor AND a.guild_id=target
        ) r JOIN pj_characters c ON c.character_id=r.member AND c.chat_epoch=c.session_epoch
            JOIN pj_world_channels w ON w.incarnation=c.chat_worker
        WHERE w.incarnation<>worker AND w.chat_worker=w.incarnation AND NOT w.draining
          AND w.chat_until>statement_timestamp() AND w.leased_until>statement_timestamp()
          AND NOT EXISTS (SELECT 1 FROM pj_social_relations s WHERE s.owner_char_id=c.character_id
             AND s.target_char_id=actor AND s.relation_type='BLOCKED');
    END IF;
    RETURN '{"status":"OK"}';
END;
$$;

CREATE OR REPLACE FUNCTION pj_chat_receive(worker UUID)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE messages JSONB;
BEGIN
    UPDATE pj_world_channels SET chat_worker=worker, chat_until=clock_timestamp()+INTERVAL '10 seconds'
    WHERE incarnation=worker AND NOT draining AND leased_until>statement_timestamp()
      AND (chat_worker IS DISTINCT FROM worker OR chat_until IS NULL OR chat_until<statement_timestamp()+INTERVAL '5 seconds');
    IF NOT EXISTS (SELECT 1 FROM pj_world_channels WHERE incarnation=worker AND NOT draining
        AND leased_until>statement_timestamp() AND chat_worker=worker AND chat_until>statement_timestamp()) THEN
        RETURN '{"status":"DENIED"}';
    END IF;
    DELETE FROM pj_chat_transit WHERE seq IN (SELECT seq FROM pj_chat_transit WHERE expires_at<=statement_timestamp()
        ORDER BY expires_at LIMIT 128 FOR UPDATE SKIP LOCKED);
    WITH claimed AS (
        DELETE FROM pj_chat_transit WHERE seq IN (SELECT seq FROM pj_chat_transit
            WHERE destination=worker AND expires_at>statement_timestamp() ORDER BY seq LIMIT 32 FOR UPDATE SKIP LOCKED)
        RETURNING *
    )
    SELECT jsonb_agg(jsonb_build_object('sender',sender,'recipient',recipient,'epoch',recipient_epoch::TEXT,
        'guild',guild IS NOT NULL,'message',body) ORDER BY seq) INTO messages
    FROM claimed m WHERE recipient IS NULL OR EXISTS (
        SELECT 1 FROM pj_characters c WHERE c.character_id=m.recipient AND c.chat_worker=worker
          AND c.session_epoch=m.recipient_epoch AND c.chat_epoch=c.session_epoch
          AND (m.guild IS NULL OR (SELECT count(*) FROM pj_guild_members g WHERE g.guild_id=m.guild
              AND g.character_id IN (m.sender,m.recipient))=2)
          AND NOT EXISTS (SELECT 1 FROM pj_social_relations s WHERE s.owner_char_id=m.recipient
              AND s.target_char_id=m.sender AND s.relation_type='BLOCKED')
    );
    RETURN jsonb_build_object('status','OK','messages',COALESCE(messages,'[]'::JSONB));
END;
$$;

-- Seek pagination: prices and IDs are immutable for a listing, even when
-- neighbouring rows sell or expire. Search is exact by item definition.
CREATE INDEX IF NOT EXISTS idx_pj_active_market_price ON pj_auction_listings(buyout_price,listing_id)
    WHERE status='ACTIVE';
CREATE INDEX IF NOT EXISTS idx_pj_active_market_item ON pj_auction_listings(lower(definition_id),buyout_price,listing_id)
    WHERE status='ACTIVE';

CREATE OR REPLACE FUNCTION pj_market_page(actor UUID, epoch BIGINT, kind TEXT, search TEXT,
    after_price BIGINT, after_id UUID) RETURNS JSONB LANGUAGE plpgsql STABLE AS $$
DECLARE entries JSONB;
BEGIN
    IF NOT EXISTS (SELECT 1 FROM pj_characters WHERE character_id=actor AND session_epoch=epoch AND epoch>0)
       OR kind IS NULL OR kind NOT IN ('auction','bag','bank') OR search IS NULL OR length(search)>64
       OR after_price IS NULL OR after_price<0 OR (after_id IS NULL AND after_price<>0)
       OR (kind='auction' AND after_id IS NOT NULL AND after_price=0)
       OR (kind<>'auction' AND after_price<>0) THEN RETURN '{"status":"INVALID"}'; END IF;
    IF kind='auction' THEN
        SELECT jsonb_agg(to_jsonb(p)-'cost' ORDER BY cost,id) INTO entries FROM (
            SELECT a.listing_id AS id,a.definition_id AS item,a.buyout_price::TEXT AS price,
                a.buyout_price AS cost,a.enhance_level AS level,i.quantity AS quantity,
                a.seller_char_id=actor AS own
            -- Separate one-time predicates so even a cached generic plan
            -- can seek the (item,price,id) index for a rare definition.
            -- Joining escrow before LIMIT avoids short pages from stale rows.
            FROM (
                SELECT * FROM pj_auction_listings WHERE search=''
                UNION ALL
                SELECT * FROM pj_auction_listings WHERE search<>'' AND lower(definition_id)=lower(search)
            ) a JOIN pj_inventory_items i ON i.item_instance_id=a.item_instance_id
            WHERE a.status='ACTIVE' AND a.expires_at>statement_timestamp() AND i.owner_scope='AUCTION_ESCROW'
              AND a.currency_code='GOLD'
              AND (a.buyout_price,a.listing_id)>(after_price,COALESCE(after_id,'00000000-0000-0000-0000-000000000000'::UUID))
            ORDER BY a.buyout_price,a.listing_id LIMIT 13
        ) p;
    ELSIF kind='bag' THEN
        SELECT jsonb_agg(to_jsonb(p) ORDER BY id) INTO entries FROM (
            SELECT item_instance_id AS id,definition_id AS item,enhance_level AS level,quantity
            FROM pj_inventory_items WHERE owner_character_id=actor AND owner_scope='CHAR_INV' AND equipped_slot IS NULL
              AND (search='' OR lower(definition_id)=lower(search)) AND (after_id IS NULL OR item_instance_id>after_id)
            ORDER BY item_instance_id LIMIT 13
        ) p;
    ELSE
        SELECT jsonb_agg(to_jsonb(p) ORDER BY id) INTO entries FROM (
            SELECT i.item_instance_id AS id,i.definition_id AS item,i.enhance_level AS level,i.quantity,
                b.guild_id AS guild,b.slot_index AS slot,b.revision::TEXT AS revision
            FROM pj_guild_members g JOIN pj_guild_bank_items b USING(guild_id)
                JOIN pj_inventory_items i ON i.item_instance_id=b.item_instance_id
            WHERE g.character_id=actor AND g.rank_tier>0 AND i.owner_scope='GUILD_BANK'
              AND (search='' OR lower(i.definition_id)=lower(search)) AND (after_id IS NULL OR i.item_instance_id>after_id)
            ORDER BY i.item_instance_id LIMIT 13
        ) p;
    END IF;
    RETURN jsonb_build_object('status','OK','entries',COALESCE(entries,'[]'::JSONB));
END;
$$;

INSERT INTO pj_schema_migrations(version,description) VALUES(22,'Bounded market pages and ephemeral worker chat')
    ON CONFLICT (version) DO NOTHING;
COMMIT;
