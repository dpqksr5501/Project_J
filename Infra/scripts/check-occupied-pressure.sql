DO $$
DECLARE
    original_deadline TEXT;
    extra_key UUID:=gen_random_uuid();
    account_key UUID:=gen_random_uuid();
    player_key UUID:=gen_random_uuid();
    peer_key UUID:=gen_random_uuid();
    donor JSONB:=jsonb_build_object('zone','LoadShift','worker',gen_random_uuid(),'channel',1,
        'endpoint','127.0.0.1:8281','capacity',8,'population',1,'population_seq','1','layout_generation','0',
        'draining',false,'region_version',1,'live_cut_version',1,'occupied_version',1);
    receiver JSONB:=donor||jsonb_build_object('worker',gen_random_uuid(),'channel',2,'endpoint','127.0.0.1:8282');
    pos JSONB:='{"x":-100,"y":5,"z":122,"yaw":0}';
    r JSONB;
    ack JSONB;
    token UUID;
    plan UUID;
    sample_pair JSONB;
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(account_key,'probe-move-test');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(player_key,account_key,'LoadTestOne','Test',7);
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES('LoadShift',1,-2000,-500,0,500,-1000,0,100,true),('LoadShift',2,0,-500,2000,500,1000,0,100,false);
    PERFORM pj_region_heartbeat(donor);
    PERFORM pj_region_heartbeat(receiver);
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(player_key,'LoadShift',1,(donor->>'worker')::UUID,7,pos);
    IF pj_arm_occupied_region_cut('LoadShift',1,2,'x',-250,0,0,1,2,20000,5000,120)->>'status' IS DISTINCT FROM 'INVALID'
        THEN RAISE EXCEPTION 'active cap exceeds recovery cap'; END IF;
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(peer_key,account_key,'LoadTestTwo','Test',7);
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(peer_key,'LoadShift',1,(donor->>'worker')::UUID,7,pos||'{"x":-99.5}');
    IF pj_arm_population_cut('LoadShift',1,2,'x',-250,0,0,2,1,20000,5000,120)->>'reason'
        IS DISTINCT FROM 'NO_FITTING_GROUP' THEN RAISE EXCEPTION 'split a co-located group'; END IF;
    UPDATE pj_region_sessions SET position=pos||'{"x":-180.25}' WHERE character_id=peer_key;
    IF pj_arm_population_cut('LoadShift',1,2,'x',-250,1,0,2,1,20000,5000,120)->>'status'
        IS DISTINCT FROM 'STALE' THEN RAISE EXCEPTION 'old layout'; END IF;
    IF pj_start_region_balance('LoadShift',1,2,'x',-250,0,0,2,1,20000,5000,120,9)->>'status' IS DISTINCT FROM 'INVALID'
        THEN RAISE EXCEPTION 'unbounded adjustment'; END IF;
    r:=pj_start_region_balance('LoadShift',1,2,'x',-250,0,0,2,1,20000,5000,120,3);
    IF r->>'edge_cm' IS DISTINCT FROM '-180' OR r->>'candidate_count' IS DISTINCT FROM '1' OR
        r->>'recovery_count' IS DISTINCT FROM '1' THEN RAISE EXCEPTION 'negative coordinate edge %',r; END IF;
    plan:=(r->>'cut_id')::UUID;
    IF r->>'status' IS DISTINCT FROM 'PROBING' OR
        pj_region_heartbeat(donor||'{"population_seq":"2"}')#>>'{live_probe,probe_limit}' IS DISTINCT FROM '1'
        OR (pj_region_heartbeat(receiver||'{"population_seq":"2"}')->'live_probe') ? 'probe_limit'
        THEN RAISE EXCEPTION 'wrong load probe owner'; END IF;
    FOR i IN 1..7 LOOP
        sample_pair:=jsonb_build_object('probe_id',plan,'population_seq',i+2,'probe_samples',i*150,'probe_clear',true);
        PERFORM pj_region_heartbeat(receiver||sample_pair||'{"probe_p95_us":10000}');
        r:=pj_region_heartbeat(donor||sample_pair||jsonb_build_object('probe_p95_us',25000,'probe_clear',i<>2,
            'layout_generation',CASE WHEN i=4 THEN '1' ELSE '0' END));
        IF r ? 'live_cut' OR (i<7 AND r#>>'{live_probe,probe_limit}' IS DISTINCT FROM '1')
            OR EXISTS (SELECT FROM pj_world_login_tickets WHERE zone_id='LoadShift')
            OR (SELECT session_epoch FROM pj_characters WHERE character_id=player_key)<>7
            THEN RAISE EXCEPTION 'premature promotion or lost controller at %',i; END IF;
    END LOOP;
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=plan AND state='PENDING' AND pressure->>'streak'='3')
        THEN RAISE EXCEPTION 'missing sustained pressure'; END IF;
    ack:=jsonb_build_object('live_cut_id',plan,'live_cut_ack','READY');
    PERFORM pj_region_heartbeat(receiver||ack||'{"population_seq":"10"}');
    r:=pj_region_heartbeat(donor||'{"population_seq":"10"}');
    IF r#>>'{live_cut,active_limit}' IS DISTINCT FROM '1' THEN RAISE EXCEPTION 'missing departure grant'; END IF;
    PERFORM pj_region_heartbeat(donor||ack||jsonb_build_object('population_seq','11','released_recoveries',1,
        'departures',jsonb_build_array(jsonb_build_object('id',player_key,'epoch','7','position',pos))));
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=plan AND state='APPLIED' AND active_moved=1)
        OR pj_region_owner(peer_key,'LoadShift') IS DISTINCT FROM 1
        OR pj_region_owner(player_key,'LoadShift') IS DISTINCT FROM 2 THEN RAISE EXCEPTION 'missing atomic load handoff'; END IF;
    -- The first movement must settle completely before another can be proposed.
    donor:=donor||'{"layout_generation":"1","population_seq":"12"}';
    receiver:=receiver||'{"layout_generation":"1","population_seq":"11"}';
    PERFORM pj_region_heartbeat(receiver);
    r:=pj_region_heartbeat(donor);
    IF r ? 'live_probe' OR pj_stop_region_balance('LoadShift',gen_random_uuid())
        THEN RAISE EXCEPTION 'missed cooldown or stale cancellation'; END IF;
    BEGIN
        UPDATE pj_region_live_cuts SET expires_at=clock_timestamp()-interval '1 second' WHERE cut_id=plan;
        PERFORM pj_region_heartbeat(donor||'{"population_seq":"13"}');
        IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=plan AND balance IS NULL AND state='APPLIED')
            THEN RAISE EXCEPTION 'outstanding ticket must stop further movement'; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    SELECT ticket INTO STRICT token FROM pj_world_login_tickets WHERE region_cut=plan;
    r:=pj_redeem_region_login(receiver||jsonb_build_object('ticket',token,'population_seq','12'));
    IF r->>'status' IS DISTINCT FROM 'OK' THEN RAISE EXCEPTION 'balance redemption %',r; END IF;
    UPDATE pj_region_live_cuts SET expires_at=clock_timestamp()-interval '1 second' WHERE cut_id=plan;
    BEGIN
        IF NOT pj_stop_region_balance('LoadShift',plan) OR pj_stop_region_balance('LoadShift',plan)
            THEN RAISE EXCEPTION 'wrong stop ownership'; END IF;
        r:=pj_region_heartbeat(donor||'{"population_seq":"13"}');
        IF r ? 'live_probe' THEN RAISE EXCEPTION 'moved after stop'; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    BEGIN
        UPDATE pj_world_channels SET incarnation=gen_random_uuid() WHERE zone_id='LoadShift' AND channel_id=2;
        PERFORM pj_region_heartbeat(donor||'{"population_seq":"13"}');
        IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=plan AND balance IS NULL)
            THEN RAISE EXCEPTION 'inherited schedule after replacement'; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    BEGIN
        UPDATE pj_region_live_cuts SET balance=jsonb_set(balance,'{until}',to_jsonb(clock_timestamp()+interval '25 seconds'))
            WHERE cut_id=plan;
        PERFORM pj_region_heartbeat(donor||'{"population_seq":"13"}');
        IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=plan AND balance IS NULL)
            THEN RAISE EXCEPTION 'not enough time for another pressure window'; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    BEGIN
        PERFORM pj_region_heartbeat((donor-'live_cut_version')||'{"population_seq":"13"}');
        IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=plan AND balance IS NOT NULL AND state='APPLIED')
            THEN RAISE EXCEPTION 'legacy heartbeat moved boundary'; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    PERFORM pj_region_heartbeat(donor);
    PERFORM pj_region_heartbeat(donor||'{"layout_generation":"0","population_seq":"13"}');
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=plan AND balance IS NOT NULL)
        THEN RAISE EXCEPTION 'replay or wrong generation advanced policy'; END IF;
    -- A denser strip would require a third round. Exercise renewal
    -- and roll it back before the ordinary two-transfer fixture below.
    BEGIN
        INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
            VALUES(extra_key,account_key,'LoadTestExtra','Test',7);
        INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
            VALUES(extra_key,'LoadShift',1,(donor->>'worker')::UUID,7,pos||'{"x":-225.75}');
        SELECT balance->>'until' INTO STRICT original_deadline FROM pj_region_live_cuts WHERE cut_id=plan;
        r:=pj_region_heartbeat(donor||'{"population_seq":"14"}');
        IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id='LoadShift' AND cut_id<>plan
            AND state='PROBING' AND balance->>'remaining'='1' AND balance->>'until'=original_deadline
            AND (donor_after->>'max_x')::INT=-225 AND pressure->>'streak'='0')
            THEN RAISE EXCEPTION 'renewal extended deadline or lost the remaining cap %',r; END IF;
        IF pj_stop_region_balance('LoadShift',plan) THEN RAISE EXCEPTION 'old plan stopped the new probe'; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    r:=pj_region_heartbeat(donor||'{"population_seq":"14"}');
    IF r#>>'{live_probe,probe_limit}' IS DISTINCT FROM '1' OR NOT EXISTS (
        SELECT FROM pj_region_live_cuts WHERE zone_id='LoadShift' AND cut_id<>plan AND state='PROBING'
          AND (donor_after->>'max_x')::INT=-250 AND pressure->>'streak'='0' AND balance IS NULL)
        OR pj_region_owner(peer_key,'LoadShift') IS DISTINCT FROM 1
        THEN RAISE EXCEPTION 'new probe did not start from zero or inherited ownership %',r; END IF;
    plan:=(r#>>'{live_probe,id}')::UUID;
    BEGIN
        IF pj_cancel_live_region_cut('LoadShift',plan)->>'status' IS DISTINCT FROM 'CANCELLED'
            THEN RAISE EXCEPTION 'new probe not independently cancellable'; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    FOR i IN 1..3 LOOP
        sample_pair:=jsonb_build_object('probe_id',plan,'population_seq',i+15,'probe_samples',i*150,'probe_clear',true);
        PERFORM pj_region_heartbeat(receiver||sample_pair||'{"probe_p95_us":10000}');
        r:=pj_region_heartbeat(donor||sample_pair||'{"probe_p95_us":25000}');
        IF i<3 AND NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=plan AND state='PROBING')
            THEN RAISE EXCEPTION 'pressure from previous cut was reused'; END IF;
    END LOOP;
    ack:=jsonb_build_object('live_cut_id',plan,'live_cut_ack','READY');
    PERFORM pj_region_heartbeat(receiver||ack||'{"population_seq":"19"}');
    r:=pj_region_heartbeat(donor||'{"population_seq":"19"}');
    IF r#>>'{live_cut,active_limit}' IS DISTINCT FROM '1' THEN RAISE EXCEPTION 'second release %',r; END IF;
    PERFORM pj_region_heartbeat(donor||ack||jsonb_build_object('population_seq','20','released_recoveries',1,
        'departures',jsonb_build_array(jsonb_build_object('id',peer_key,'epoch','7','position',pos||'{"x":-180.25}'))));
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=plan AND state='APPLIED' AND active_moved=1 AND balance IS NULL)
        OR pj_region_owner(peer_key,'LoadShift') IS DISTINCT FROM 2
        OR (SELECT session_epoch FROM pj_characters WHERE character_id=player_key)<>9
        THEN RAISE EXCEPTION 'second handoff or first owner changed'; END IF;
    PERFORM pj_region_heartbeat(receiver||'{"population_seq":"20","layout_generation":"2"}');
    SELECT ticket INTO STRICT token FROM pj_world_login_tickets WHERE region_cut=plan;
    r:=pj_redeem_region_login(receiver||jsonb_build_object('ticket',token,'population_seq','21','layout_generation','2'));
    IF r->>'status' IS DISTINCT FROM 'OK' THEN RAISE EXCEPTION 'second entry %',r; END IF;
    donor:=donor||'{"layout_generation":"0","population_seq":"1"}';
    receiver:=receiver||'{"layout_generation":"0","population_seq":"1"}';
    -- Reverse orientation and a different axis. Keep a group on the exact
    -- half-open endpoint on the donor when the receiver has a single slot.
    donor:=donor||jsonb_build_object('zone','LoadNorth','worker',gen_random_uuid(),'endpoint','127.0.0.1:8283');
    receiver:=receiver||jsonb_build_object('zone','LoadNorth','worker',gen_random_uuid(),'endpoint','127.0.0.1:8284',
        'population',7);
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES('LoadNorth',1,-500,0,500,2000,0,1000,100,true),('LoadNorth',2,-500,-2000,500,0,0,-1000,100,false);
    PERFORM pj_region_heartbeat(donor);
    PERFORM pj_region_heartbeat(receiver);
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(peer_key,'LoadNorth',1,(donor->>'worker')::UUID,7,pos||'{"y":0}'),
              (player_key,'LoadNorth',1,(donor->>'worker')::UUID,8,pos||'{"y":184}');
    r:=pj_arm_population_cut('LoadNorth',1,2,'y',350,0,0,2,2,20000,5000,120);
    IF r->>'edge_cm' IS DISTINCT FROM '184' OR r->>'active_limit' IS DISTINCT FROM '1'
        OR pj_cancel_live_region_cut('LoadNorth',(r->>'cut_id')::UUID)->>'status' IS DISTINCT FROM 'CANCELLED'
        OR pj_region_owner(peer_key,'LoadNorth') IS DISTINCT FROM 1 THEN RAISE EXCEPTION 'receiver bound or cancellation %',r; END IF;
END;
$$;
