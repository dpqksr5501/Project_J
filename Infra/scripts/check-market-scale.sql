-- Isolated test database only. Leave neither fixtures nor session settings.
BEGIN;
SET LOCAL statement_timeout = '30s';
DO $$
DECLARE
    principal UUID := gen_random_uuid();
    vendor UUID := gen_random_uuid();
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(principal,'market-load-' || principal);
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(vendor,principal,'Market load probe','GreatSword',1);
    INSERT INTO pj_inventory_items(item_instance_id,owner_character_id,owner_scope,definition_id)
        SELECT md5('probe' || n)::UUID,vendor,'AUCTION_ESCROW',
               CASE WHEN n>50000 THEN 'ProbeRare' ELSE 'Probe' || (n % 100) END
        FROM generate_series(1,50025) n;
    INSERT INTO pj_auction_listings(seller_char_id,item_instance_id,definition_id,buyout_price,expires_at)
        SELECT vendor,item_instance_id,definition_id,
               CASE WHEN definition_id='ProbeRare' THEN 2000 ELSE 1+(slot % 1000) END,now()+interval '1 hour'
        FROM (SELECT item_instance_id,definition_id,row_number() OVER () AS slot
              FROM pj_inventory_items WHERE owner_character_id=vendor) q;
END;
$$;
ANALYZE pj_inventory_items;
ANALYZE pj_auction_listings;
DO $$
DECLARE
    vendor UUID := (SELECT character_id FROM pj_characters WHERE char_name='Market load probe');
    first_page JSONB;
    second_page JSONB;
    mode TEXT;
    started TIMESTAMPTZ;
    samples DOUBLE PRECISION[];
BEGIN
    FOREACH mode IN ARRAY ARRAY['auto','force_generic_plan'] LOOP
        PERFORM set_config('plan_cache_mode',mode,true);
        samples := '{}';
        FOR trial IN 1..33 LOOP
            started := clock_timestamp();
            first_page := pj_market_page(vendor,1,'auction','proberare',0,NULL)->'entries';
            second_page := pj_market_page(vendor,1,'auction','ProbeRare',2000,(first_page#>>'{11,id}')::UUID)->'entries';
            IF trial>1 THEN samples := array_append(samples,extract(epoch FROM clock_timestamp()-started)*1000); END IF;
            IF jsonb_array_length(first_page) IS DISTINCT FROM 13 OR jsonb_array_length(second_page) IS DISTINCT FROM 13
                OR first_page#>>'{12,id}' IS DISTINCT FROM second_page#>>'{0,id}'
                OR (SELECT count(DISTINCT entry->>'id') FROM jsonb_array_elements(first_page || second_page) entry
                    WHERE entry->>'item'='ProbeRare' AND entry->>'price'='2000') <> 25
                THEN RAISE EXCEPTION 'Lost, repeated or unrelated listing with equal-price cursor'; END IF;
        END LOOP;
        RAISE NOTICE 'MARKET_SCALE active=50025 mode=% pairs=32 median_ms=% p95_ms=%',mode,
            (SELECT round(percentile_disc(.5) WITHIN GROUP(ORDER BY n)::numeric,3) FROM unnest(samples) n),
            (SELECT round(percentile_disc(.95) WITHIN GROUP(ORDER BY n)::numeric,3) FROM unnest(samples) n);
        first_page := pj_market_page(vendor,1,'auction','',0,NULL)->'entries';
        second_page := pj_market_page(vendor,1,'auction','',(first_page#>>'{11,price}')::BIGINT,
            (first_page#>>'{11,id}')::UUID)->'entries';
        IF jsonb_array_length(first_page) IS DISTINCT FROM 13 OR jsonb_array_length(second_page) IS DISTINCT FROM 13
            OR first_page#>>'{12,id}' IS DISTINCT FROM second_page#>>'{0,id}'
            OR pj_market_page(vendor,1,'auction','MissingProbe',0,NULL)->'entries' IS DISTINCT FROM '[]'::JSONB
            THEN RAISE EXCEPTION 'Unfiltered page or absent item result was incorrect'; END IF;
    END LOOP;
END;
$$;
ROLLBACK;
