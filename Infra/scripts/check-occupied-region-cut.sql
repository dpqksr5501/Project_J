DO $$
DECLARE
    acct UUID := gen_random_uuid();
    a UUID := gen_random_uuid();
    b UUID := gen_random_uuid();
    west JSONB := jsonb_build_object('zone','OccupiedCut','worker',gen_random_uuid(),'channel',1,
        'endpoint','127.0.0.1:8211','capacity',8,'population',2,'population_seq','1','layout_generation','0',
        'draining',false,'region_version',1,'live_cut_version',1,'occupied_version',1);
    east JSONB := west || jsonb_build_object('worker',gen_random_uuid(),'channel',2,'endpoint','127.0.0.1:8212');
    pos JSONB := '{"x":-200,"y":3.25,"z":100,"yaw":91}';
    moved JSONB := pos || '{"x":-85.5}';
    response JSONB;
    ack JSONB;
    release JSONB;
    cut UUID;
    token UUID;
    recovery JSONB;
    old_receiver JSONB;
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(acct,'occupied-user');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(a,acct,'ActiveStripOne','Test',7),(b,acct,'ActiveStripTwo','Test',9);
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES('OccupiedCut',1,-2000,-500,0,500,-1000,0,100,true),('OccupiedCut',2,0,-500,2000,500,1000,0,100,false);
    PERFORM pj_region_heartbeat(west);
    PERFORM pj_region_heartbeat(east);
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(a,'OccupiedCut',1,(west->>'worker')::UUID,7,pos),(b,'OccupiedCut',1,(west->>'worker')::UUID,9,pos);
    IF pj_begin_occupied_region_cut('OccupiedCut',1,2,'x',-250,0,0,2,3)->>'status' IS DISTINCT FROM 'INVALID'
        THEN RAISE EXCEPTION 'invalid bound'; END IF;
    response := pj_begin_occupied_region_cut('OccupiedCut',1,2,'x',-250,0,0,2,2);
    cut := (response->>'cut_id')::UUID;
    ack := jsonb_build_object('live_cut_id',cut,'live_cut_ack','READY');
    IF pj_region_heartbeat(west || '{"population_seq":"2"}') ? 'live_cut' THEN RAISE EXCEPTION 'early release'; END IF;
    PERFORM pj_region_heartbeat(east || ack || '{"population_seq":"2"}');
    response := pj_region_heartbeat(west || '{"population_seq":"3"}');
    IF response#>>'{live_cut,active_limit}' IS DISTINCT FROM '2' THEN RAISE EXCEPTION 'unprepared %',response; END IF;
    release := west || ack || jsonb_build_object('population_seq','4','released_recoveries',2,'departures',
        jsonb_build_array(jsonb_build_object('id',a,'epoch','7','position',moved),
                          jsonb_build_object('id',b,'epoch','9','position',moved)));
    BEGIN
        UPDATE pj_world_channels SET leased_until=clock_timestamp()-INTERVAL '1 second' WHERE zone_id='OccupiedCut' AND channel_id=2;
        PERFORM pj_region_heartbeat(release);
        IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=cut AND reason='LEASE_EXPIRED')
            OR pj_region_owner(a,'OccupiedCut')<>1 OR EXISTS (SELECT FROM pj_world_login_tickets WHERE zone_id='OccupiedCut')
            THEN RAISE EXCEPTION 'lost receiver committed'; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    BEGIN
        -- The second reservation runs out of space after the first succeeded.
        UPDATE pj_world_channels SET capacity=3 WHERE zone_id='OccupiedCut' AND channel_id=2;
        PERFORM pj_region_heartbeat(release);
        IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=cut AND reason='HANDOFF_FAILED')
            OR EXISTS (SELECT FROM pj_world_login_tickets WHERE zone_id='OccupiedCut')
            OR EXISTS (SELECT FROM pj_world_regions WHERE zone_id='OccupiedCut' AND layout_generation<>0)
            OR EXISTS (SELECT FROM pj_region_sessions WHERE zone_id='OccupiedCut' AND (channel_id<>1 OR position<>pos))
            OR (SELECT sum(session_epoch) FROM pj_characters WHERE character_id IN (a,b))<>16
            THEN RAISE EXCEPTION 'partial commit'; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    BEGIN
        PERFORM pj_region_heartbeat(jsonb_set(release,'{departures,0,epoch}','"6"'));
        IF pj_region_owner(a,'OccupiedCut')<>1 OR EXISTS (SELECT FROM pj_world_login_tickets WHERE zone_id='OccupiedCut')
            THEN RAISE EXCEPTION 'outdated epoch'; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    response := pj_region_heartbeat(release);
    IF response->>'waiting_cut' IS DISTINCT FROM cut::TEXT OR response ? 'arrivals' OR pj_region_owner(a,'OccupiedCut')<>2
        OR NOT EXISTS (SELECT FROM pj_region_sessions WHERE character_id=a AND zone_id='OccupiedCut' AND worker IS NULL
            AND session_epoch=8 AND position=moved) THEN RAISE EXCEPTION 'missing commit %',response; END IF;
    SELECT ticket INTO STRICT token FROM pj_world_login_tickets WHERE character_id=a AND region_cut=cut;
    IF pj_redeem_region_login(east || jsonb_build_object('ticket',token,'population_seq','4'))->>'status'<>'CONFLICT'
        THEN RAISE EXCEPTION 'unconfirmed destination'; END IF;
    PERFORM pj_region_heartbeat(east || '{"population_seq":"3","layout_generation":"1"}');
    PERFORM pj_region_heartbeat(release || '{"population_seq":"5"}'); -- discard delivery
    response := pj_region_heartbeat(release || '{"population_seq":"6"}');
    IF response->>'travel_cut' IS DISTINCT FROM cut::TEXT OR NOT (response->'arrivals' @>
        jsonb_build_array(jsonb_build_object('ticket',token,'epoch','7','id',a))) THEN RAISE EXCEPTION 'lost reply %',response; END IF;
    BEGIN
        UPDATE pj_characters SET session_epoch=12 WHERE character_id=a;
        response := pj_redeem_region_login(east || jsonb_build_object('ticket',token,'population_seq','4'));
        IF response->>'reason' IS DISTINCT FROM 'REGION_CUT_STALE' OR NOT EXISTS (SELECT FROM pj_world_login_tickets WHERE ticket=token)
            OR (SELECT session_epoch FROM pj_characters WHERE character_id=a)<>12 THEN RAISE EXCEPTION 'stale login %',response; END IF;
        RAISE SQLSTATE 'PJ099';
    EXCEPTION WHEN SQLSTATE 'PJ099' THEN NULL;
    END;
    response := pj_redeem_region_login(east || jsonb_build_object('ticket',token,'population_seq','4'));
    IF response->>'epoch' IS DISTINCT FROM '9' OR response->'region_position' IS DISTINCT FROM moved
        OR pj_redeem_region_login(east || jsonb_build_object('ticket',token,'population_seq','5'))->>'status'<>'CONFLICT'
        THEN RAISE EXCEPTION 'ticket replay %',response; END IF;
    -- Destination crash after commit. Old token cannot be redeemed by the replacement.
    SELECT ticket INTO STRICT token FROM pj_world_login_tickets WHERE character_id=b AND region_cut=cut;
    UPDATE pj_world_channels SET leased_until=clock_timestamp()-INTERVAL '1 second' WHERE zone_id='OccupiedCut' AND channel_id=2;
    old_receiver := east;
    east := east || jsonb_build_object('worker',gen_random_uuid(),'population_seq','6');
    PERFORM pj_region_heartbeat(east);
    IF pj_redeem_region_login(east || jsonb_build_object('ticket',token,'population_seq','7'))->>'status'<>'CONFLICT'
        THEN RAISE EXCEPTION 'new worker redeemed old ticket'; END IF;
    recovery := pj_player_channel_route('occupied-user',b,'OccupiedCut',2,NULL,false);
    response := pj_redeem_region_login(east || jsonb_build_object('ticket',recovery->>'ticket','population_seq','8'));
    IF response->>'epoch' IS DISTINCT FROM '11' OR response->'region_position' IS DISTINCT FROM moved
        THEN RAISE EXCEPTION 'worker loss % %',recovery,response; END IF;
    UPDATE pj_world_channels SET leased_until=clock_timestamp()-INTERVAL '1 second' WHERE zone_id='OccupiedCut' AND channel_id=2;
    IF pj_region_heartbeat(old_receiver || '{"population_seq":"100"}')->>'reason' IS DISTINCT FROM 'REGION_LAYOUT_RETIRED'
        THEN RAISE EXCEPTION 'old worker resumed after replacement'; END IF;
END;
$$;
