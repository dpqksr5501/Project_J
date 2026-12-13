-- Occupied edge: two connected workers, an active traveller and a logged-out
-- recovery record. The traveller must complete real ticket redemption first.
DO $$
DECLARE
    account UUID := gen_random_uuid();
    actor UUID := gen_random_uuid();
    offline UUID := gen_random_uuid();
    west JSONB := jsonb_build_object('zone','PressureCut','worker',gen_random_uuid(),'channel',1,
        'endpoint','127.0.0.1:8111','capacity',8,'population',2,'population_seq','1',
        'draining',false,'region_version',1,'live_cut_version',1);
    east JSONB := west || jsonb_build_object('worker',gen_random_uuid(),'channel',2,'endpoint','127.0.0.1:8112');
    pos JSONB := '{"x":-200,"y":3.25,"z":100,"yaw":91}';
    transfer JSONB;
    intent JSONB;
    r JSONB;
    cut UUID;
    ack JSONB;
    entry JSONB;
    i INT;
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(account,'pressure-user');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(actor,account,'LiveTraveller','Test',7),(offline,account,'SavedLocation','Test',9);
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES('PressureCut',1,-2000,-500,0,500,-1000,0,100,true),('PressureCut',2,0,-500,2000,500,1000,0,100,false);
    PERFORM pj_region_heartbeat(west);
    PERFORM pj_region_heartbeat(east);
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(actor,'PressureCut',1,(west->>'worker')::UUID,7,'{"x":-100,"y":10,"z":100,"yaw":0}'),
              (offline,'PressureCut',1,(west->>'worker')::UUID,9,pos);
    IF pj_begin_live_region_cut('PressureCut',1,2,'x',-250,0,0,1)->>'reason' IS DISTINCT FROM 'RECOVERY_IN_STRIP'
        OR pj_begin_live_region_cut('PressureCut',1,2,'x',-250,0,0,65)->>'status' IS DISTINCT FROM 'INVALID'
        THEN RAISE EXCEPTION 'move limit bypassed'; END IF;
    r := pj_begin_live_region_cut('PressureCut',1,2,'x',-250,0,0,2);
    ack := jsonb_build_object('live_cut_id',r->>'cut_id','live_cut_ack','READY');
    PERFORM pj_region_heartbeat(west || ack || '{"population_seq":"2"}');
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id='PressureCut' AND reason='RECOVERY_NOT_RELEASED')
        THEN RAISE EXCEPTION 'legacy worker implicitly released players'; END IF;
    r := pj_arm_live_region_cut('PressureCut',1,2,'x',-250,0,0,1,20000,5000,120);
    IF pj_cancel_live_region_cut('PressureCut',(r->>'cut_id')::UUID)->>'status' IS DISTINCT FROM 'CANCELLED'
        OR pj_arm_live_region_cut('PressureCut',1,2,'x',-250,0,0,1,20000,21000,120)->>'status' IS DISTINCT FROM 'INVALID'
        THEN RAISE EXCEPTION 'probe cancellation or invalid threshold'; END IF;
    r := pj_arm_live_region_cut('PressureCut',1,2,'x',-250,0,0,1,20000,5000,120);
    cut := (r->>'cut_id')::UUID;
    IF r->>'status' IS DISTINCT FROM 'PROBING' THEN RAISE EXCEPTION 'failed to arm %',r; END IF;
    r := pj_region_heartbeat(west || '{"population_seq":"3"}');
    IF r#>>'{live_probe,id}' IS DISTINCT FROM cut::TEXT OR r ? 'live_cut' THEN RAISE EXCEPTION 'probe fenced play'; END IF;
    FOR i IN 1..3 LOOP
        PERFORM pj_region_heartbeat(west || jsonb_build_object('population_seq',i+3,'probe_id',cut,
            'probe_samples',i*150,'probe_p95_us',29000,'probe_clear',false));
        PERFORM pj_region_heartbeat(east || jsonb_build_object('population_seq',i+3,'probe_id',cut,
            'probe_samples',i*150,'probe_p95_us',11000,'probe_clear',true));
    END LOOP;
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=cut AND state='PROBING' AND pressure->>'streak'='0')
        THEN RAISE EXCEPTION 'occupied strip was taken'; END IF;
    intent := west || jsonb_build_object('character_id',actor,'session_epoch','7','action','prepare',
        'position','{"x":10,"y":0,"z":100,"yaw":0}'::JSONB);
    transfer := pj_region_transfer(gen_random_uuid(),intent);
    r := pj_redeem_region_login(east || jsonb_build_object('ticket',transfer->>'ticket','population_seq','7'));
    IF r->>'epoch' IS DISTINCT FROM '8' OR pj_region_owner(actor,'PressureCut')<>2
        OR pj_region_transfer(gen_random_uuid(),intent)->>'status' IS DISTINCT FROM 'CONFLICT'
        THEN RAISE EXCEPTION 'ordinary handoff interrupted or old authority retained %',r; END IF;
    -- Replays and an intervening cool sample break the streak.
    FOR i IN 4..9 LOOP
        PERFORM pj_region_heartbeat(west || jsonb_build_object('population_seq',i+5,'probe_id',cut,
            'probe_samples',CASE WHEN i=5 THEN 600 ELSE i*150 END,
            'probe_p95_us',CASE WHEN i=6 THEN 18000 ELSE 29000 END,'probe_clear',true));
        PERFORM pj_region_heartbeat(east || jsonb_build_object('population_seq',i+5,'probe_id',cut,
            'probe_samples',i*150,'probe_p95_us',11000,'probe_clear',true));
        IF i<9 AND NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=cut AND state='PROBING')
            THEN RAISE EXCEPTION 'short pressure burst shifted edge at %',i; END IF;
    END LOOP;
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=cut AND state='PENDING')
        THEN RAISE EXCEPTION 'no pressure proposal %',(SELECT pressure FROM pj_region_live_cuts WHERE cut_id=cut); END IF;
    IF pj_player_channel_route('pressure-user',offline,'PressureCut',1,NULL,false)->>'status' IS DISTINCT FROM 'UNAVAILABLE'
        OR pj_issue_player_exact_login('pressure-user',offline,'PressureCut',1)->>'status' IS DISTINCT FROM 'UNAVAILABLE'
        THEN RAISE EXCEPTION 'issued a login while donor holds a reduced strip'; END IF;
    r := pj_region_heartbeat(west || '{"population_seq":"15"}');
    IF r#>>'{live_cut,recoveries,0}' IS DISTINCT FROM offline::TEXT THEN RAISE EXCEPTION 'wrong release set %',r; END IF;
    ack := jsonb_build_object('live_cut_id',cut,'live_cut_ack','READY');
    PERFORM pj_region_heartbeat(west || ack || '{"population_seq":"16","released_recoveries":1}');
    BEGIN
        UPDATE pj_region_sessions SET checkpoint_seq=1 WHERE character_id=offline AND zone_id='PressureCut';
        PERFORM pj_region_heartbeat(east || ack || '{"population_seq":"16"}');
        IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=cut AND reason='RECOVERY_CHANGED')
            OR pj_region_owner(offline,'PressureCut')<>1 THEN RAISE EXCEPTION 'changed checkpoint was moved'; END IF;
        RAISE SQLSTATE 'PJ030';
    EXCEPTION WHEN SQLSTATE 'PJ030' THEN NULL;
    END;
    r := pj_region_heartbeat(east || ack || '{"population_seq":"16"}');
    IF r#>>'{region,min_x}' IS DISTINCT FROM '-250'
        OR NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=cut AND recoveries_moved=1 AND recovery_plan IS NULL)
        OR NOT EXISTS (SELECT FROM pj_region_sessions
        WHERE character_id=offline AND zone_id='PressureCut' AND channel_id=2 AND worker IS NULL
            AND position=pos AND session_epoch=9) THEN RAISE EXCEPTION 'offline reassignment %',r; END IF;
    entry := pj_player_channel_route('pressure-user',offline,'PressureCut',1,NULL,false);
    r := pj_redeem_region_login(east || jsonb_build_object('ticket',entry->>'ticket','population_seq','17'));
    IF entry->>'channel' IS DISTINCT FROM '2' OR r->>'epoch' IS DISTINCT FROM '10' OR r->'region_position' IS DISTINCT FROM pos
        THEN RAISE EXCEPTION 'recovery lost its coordinate or epoch % %',entry,r; END IF;
END;
$$;
