BEGIN;

-- Keep sale/expiry history while allowing an item returned by mail to be listed again.
CREATE UNIQUE INDEX IF NOT EXISTS idx_pj_auction_active_item
    ON pj_auction_listings(item_instance_id) WHERE status = 'ACTIVE';
ALTER TABLE pj_auction_listings DROP CONSTRAINT IF EXISTS pj_auction_listings_item_instance_id_key;
CREATE INDEX IF NOT EXISTS idx_pj_auction_expiry
    ON pj_auction_listings(expires_at, listing_id) WHERE status = 'ACTIVE';

-- Reusing an emptied slot must not make an earlier withdrawal request valid.
-- Existing slot revisions survive the migration and sequence values never reset.
LOCK TABLE pj_guild_bank_items IN SHARE ROW EXCLUSIVE MODE;
DO $$
BEGIN
    IF to_regclass('pj_guild_slot_revision') IS NULL THEN
        CREATE SEQUENCE pj_guild_slot_revision;
        PERFORM setval('pj_guild_slot_revision',
            GREATEST(1, COALESCE((SELECT max(revision) FROM pj_guild_bank_items), 0) + 1), FALSE);
    END IF;
END;
$$;
ALTER TABLE pj_guild_bank_items ALTER COLUMN revision SET DEFAULT nextval('pj_guild_slot_revision');
ALTER TABLE pj_guild_members ALTER COLUMN withdraw_day SET DEFAULT ((CURRENT_TIMESTAMP AT TIME ZONE 'UTC')::date);

CREATE OR REPLACE FUNCTION pj_online_commerce(p_key UUID, p_req JSONB)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    actor UUID := (p_req->>'character_id')::UUID;
    epoch BIGINT := (p_req->>'session_epoch')::BIGINT;
    kind TEXT := p_req->>'kind';
    inventory_rev BIGINT;
    item pj_inventory_items%ROWTYPE;
    price BIGINT;
    duration INT;
    fee BIGINT := 0;
    seller_after BIGINT;
    sink_after BIGINT;
    sink CONSTANT UUID := '00000002-0000-0000-0000-000000000002';
    ledger_id UUID;
    listing UUID;
    guild UUID;
    slot INT;
    slot_rev BIGINT;
    bank_item UUID;
    member pj_guild_members%ROWTYPE;
    allowed INT;
    used INT;
    today DATE;
    mail UUID;
    intent JSONB := p_req;
    prior JSONB;
    outcome JSONB;
BEGIN
    IF p_key IS NULL OR actor IS NULL OR COALESCE(epoch,0) < 1 OR kind IS NULL OR kind NOT IN ('list','withdraw')
        OR actor IN (sink,'00000001-0000-0000-0000-000000000001'::UUID,'00000003-0000-0000-0000-000000000003'::UUID)
        THEN RETURN '{"status":"INVALID"}'; END IF;
    -- The game server derives this guard from its current snapshot on every RPC.
    -- A duplicate user intent can therefore carry the post-commit revision.
    IF kind = 'list' THEN intent := p_req - 'expected_inventory_revision'; END IF;
    prior := pj_replay_command(p_key, 'online_commerce', intent);
    SELECT c.inventory_revision INTO inventory_rev FROM pj_characters c JOIN pj_accounts a USING (account_id)
        WHERE c.character_id = actor AND c.session_epoch = epoch AND a.status = 'ACTIVE' FOR UPDATE OF c;
    IF NOT FOUND THEN RETURN '{"status":"CONFLICT"}'; END IF;
    IF prior IS NOT NULL THEN
        IF prior->>'status' <> 'REPLAYED' THEN RETURN prior; END IF;
        RETURN pj_online_inventory(actor, epoch) || (prior->'receipt') || prior;
    END IF;

    IF kind = 'list' THEN
        price := (p_req->>'price')::BIGINT;
        duration := (p_req->>'duration')::INT;
        IF COALESCE(price,0) <= 0 OR COALESCE(duration,0) NOT BETWEEN 60 AND 172800
            OR COALESCE((p_req->>'expected_inventory_revision')::BIGINT,0) < 1 OR p_req->>'item' IS NULL
            THEN RETURN '{"status":"INVALID"}'; END IF;
        IF inventory_rev <> (p_req->>'expected_inventory_revision')::BIGINT THEN
            RETURN pj_online_inventory(actor, epoch) || '{"status":"STALE"}'::JSONB;
        END IF;
        SELECT * INTO item FROM pj_inventory_items WHERE item_instance_id = (p_req->>'item')::UUID
            AND owner_character_id = actor AND owner_scope = 'CHAR_INV' AND equipped_slot IS NULL FOR UPDATE;
        IF NOT FOUND THEN RETURN pj_online_inventory(actor, epoch) || '{"status":"STALE"}'::JSONB; END IF;

        fee := GREATEST(1, price / 20);
        INSERT INTO pj_currency_balances(owner_id,currency_code) VALUES(sink,'GOLD') ON CONFLICT DO NOTHING;
        PERFORM 1 FROM pj_currency_balances WHERE owner_id IN (sink,actor) AND currency_code = 'GOLD'
            ORDER BY owner_id FOR UPDATE;
        UPDATE pj_currency_balances SET balance = balance - fee, revision = revision + 1
            WHERE owner_id = actor AND currency_code = 'GOLD' AND balance >= fee RETURNING balance INTO seller_after;
        IF NOT FOUND THEN RETURN '{"status":"INSUFFICIENT_FUNDS"}'; END IF;
        UPDATE pj_currency_balances SET balance = balance + fee, revision = revision + 1
            WHERE owner_id = sink AND currency_code = 'GOLD' RETURNING balance INTO sink_after;
        UPDATE pj_inventory_items SET owner_scope = 'AUCTION_ESCROW', slot_index = -1, revision = revision + 1,
            updated_at = NOW() WHERE item_instance_id = item.item_instance_id;
        UPDATE pj_characters SET inventory_revision = inventory_revision + 1 WHERE character_id = actor;
        INSERT INTO pj_auction_listings(seller_char_id,item_instance_id,definition_id,enhance_level,buyout_price,expires_at)
            VALUES(actor,item.item_instance_id,item.definition_id,item.enhance_level,price,clock_timestamp() + make_interval(secs => duration))
            RETURNING listing_id INTO listing;
        ledger_id := gen_random_uuid();
        INSERT INTO pj_ledger_transactions(tx_id,idempotency_key,operation,metadata_json)
            VALUES(ledger_id,p_key,'auction_deposit',jsonb_build_object('listing_id',listing));
        INSERT INTO pj_ledger_entries(tx_id,account_id,currency_code,delta_amount,balance_after) VALUES
            (ledger_id,actor,'GOLD',-fee,seller_after),(ledger_id,sink,'GOLD',fee,sink_after);
        outcome := jsonb_build_object('status','COMMITTED','listing_id',listing,'item_instance_id',item.item_instance_id,
            'deposit',fee::TEXT,'price',price::TEXT);
    ELSE
        guild := (p_req->>'guild')::UUID;
        slot := (p_req->>'slot')::INT;
        slot_rev := (p_req->>'expected_revision')::BIGINT;
        IF guild IS NULL OR slot IS NULL OR slot NOT BETWEEN 0 AND 255 OR COALESCE(slot_rev,0) < 1
            THEN RETURN '{"status":"INVALID"}'; END IF;
        SELECT * INTO member FROM pj_guild_members WHERE guild_id = guild AND character_id = actor FOR UPDATE;
        IF NOT FOUND THEN RETURN '{"status":"DENIED"}'; END IF;
        allowed := CASE member.rank_tier WHEN 1 THEN 3 WHEN 2 THEN 20 WHEN 3 THEN 999 ELSE 0 END;
        today := (clock_timestamp() AT TIME ZONE 'UTC')::date;
        used := CASE WHEN member.withdraw_day = today THEN member.daily_withdraws ELSE 0 END;
        IF allowed = 0 OR used < 0 OR used >= allowed OR member.withdraw_day > today THEN
            RETURN '{"status":"DENIED"}';
        END IF;
        SELECT item_instance_id INTO bank_item FROM pj_guild_bank_items
            WHERE guild_id = guild AND slot_index = slot AND revision = slot_rev FOR UPDATE;
        IF NOT FOUND THEN RETURN pj_online_inventory(actor, epoch) || '{"status":"STALE"}'::JSONB; END IF;
        UPDATE pj_inventory_items SET owner_character_id = actor, owner_scope = 'MAIL_ESCROW', slot_index = -1,
            revision = revision + 1, updated_at = NOW()
            WHERE item_instance_id = bank_item AND owner_scope = 'GUILD_BANK' RETURNING * INTO item;
        IF NOT FOUND THEN RETURN '{"status":"CONFLICT"}'; END IF;
        DELETE FROM pj_guild_bank_items WHERE guild_id = guild AND slot_index = slot;
        UPDATE pj_guild_members SET daily_withdraws = used + 1, withdraw_day = today
            WHERE guild_id = guild AND character_id = actor;
        INSERT INTO pj_guild_bank_logs(guild_id,actor_char_id,action,definition_id,quantity)
            VALUES(guild,actor,'WITHDRAW',item.definition_id,item.quantity);
        INSERT INTO pj_mail_messages(recipient_char_id,sender_label,subject_key,attached_item_id,body_params_json)
            VALUES(actor,'Guild','MAIL_GUILD_WITHDRAWAL',bank_item,jsonb_build_object('guild_id',guild))
            RETURNING mail_id INTO mail;
        outcome := jsonb_build_object('status','COMMITTED','guild_id',guild,'slot',slot,
            'revision',slot_rev::TEXT,'item_instance_id',bank_item,'mail_id',mail);
    END IF;
    PERFORM pj_record_economy_audit(actor, CASE WHEN kind = 'list' THEN 'auction_deposit' ELSE 'guild_withdraw' END,
        p_key, -fee, outcome);
    INSERT INTO pj_idempotency_receipts(idempotency_key,operation,status_code,response_json,request_json)
        VALUES(p_key,'online_commerce',200,outcome,intent);
    RETURN pj_online_inventory(actor, epoch) || outcome;
EXCEPTION WHEN invalid_text_representation OR numeric_value_out_of_range THEN
    RETURN '{"status":"INVALID"}';
END;
$$;

-- Buyout and expiry both acquire the listing first, then its escrowed item.
-- The status transition and returned mail commit together or both roll back.
CREATE OR REPLACE FUNCTION pj_expire_auctions(p_limit INT)
RETURNS INT LANGUAGE plpgsql AS $$
DECLARE
    auction pj_auction_listings%ROWTYPE;
    expired INT := 0;
BEGIN
    FOR auction IN
        SELECT * FROM pj_auction_listings WHERE status = 'ACTIVE' AND expires_at <= statement_timestamp()
        ORDER BY expires_at, listing_id LIMIT LEAST(1000, GREATEST(0, COALESCE(p_limit,0))) FOR UPDATE SKIP LOCKED
    LOOP
        UPDATE pj_inventory_items SET owner_scope = 'MAIL_ESCROW', slot_index = -1,
            revision = revision + 1, updated_at = NOW() WHERE item_instance_id = auction.item_instance_id
            AND owner_character_id = auction.seller_char_id AND owner_scope = 'AUCTION_ESCROW';
        IF NOT FOUND THEN
            RAISE WARNING 'Auction % has no matching escrow item', auction.listing_id;
            CONTINUE;
        END IF;
        UPDATE pj_auction_listings SET status = 'EXPIRED', revision = revision + 1
            WHERE listing_id = auction.listing_id;
        INSERT INTO pj_mail_messages(recipient_char_id,sender_label,subject_key,attached_item_id,body_params_json)
            VALUES(auction.seller_char_id,'Auction','MAIL_AUCTION_EXPIRED',auction.item_instance_id,
                jsonb_build_object('listing_id',auction.listing_id));
        expired := expired + 1;
    END LOOP;
    RETURN expired;
END;
$$;

CREATE OR REPLACE FUNCTION pj_prune_expired_receipts(p_retention_days INT DEFAULT 7, p_batch_limit INT DEFAULT 10000)
RETURNS JSONB LANGUAGE plpgsql AS $$
DECLARE
    deleted_count INT := 0;
    safe_days INT := LEAST(3650, GREATEST(7, COALESCE(p_retention_days, 7)));
    safe_limit INT := LEAST(50000, GREATEST(100, COALESCE(p_batch_limit, 10000)));
BEGIN
    WITH doomed AS (
        SELECT idempotency_key FROM pj_idempotency_receipts
        WHERE created_at < clock_timestamp() - make_interval(days => safe_days) AND expires_at <= clock_timestamp()
        ORDER BY created_at, idempotency_key
        LIMIT safe_limit FOR UPDATE SKIP LOCKED
    )
    DELETE FROM pj_idempotency_receipts r USING doomed d WHERE r.idempotency_key = d.idempotency_key;
    GET DIAGNOSTICS deleted_count = ROW_COUNT;
    RETURN jsonb_build_object('status','OK','deleted',deleted_count,'retention_days',safe_days,
        'expired_auctions',pj_expire_auctions(LEAST(safe_limit, 256)));
END;
$$;

CREATE OR REPLACE FUNCTION pj_redeem_world_login_with_social(p_req JSONB) RETURNS JSONB
LANGUAGE plpgsql AS $$
DECLARE reply JSONB;
BEGIN
    reply := pj_redeem_world_login(p_req);
    IF reply->>'status' = 'OK' THEN
        reply := reply || pj_chat_block_snapshot((reply->>'character')::UUID) || '{"commerce_version":1}'::JSONB;
    END IF;
    RETURN reply;
END;
$$;

INSERT INTO pj_schema_migrations(version,description)
    VALUES(20,'Online auction listing and expiry, guild withdrawal and commerce capability')
    ON CONFLICT (version) DO NOTHING;
COMMIT;
