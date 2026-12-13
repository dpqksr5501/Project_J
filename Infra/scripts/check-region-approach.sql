DO $$
DECLARE
    a UUID := gen_random_uuid();
    person UUID := gen_random_uuid();
    left_side JSONB := jsonb_build_object('zone','WalkCorridor','channel',7,'worker',gen_random_uuid(),
        'capacity',10,'population',1,'endpoint','127.0.0.1:8732','population_seq','1','draining',false,
        'region_version',1,'live_cut_version',1,'occupied_version',1,'layout_generation','0');
    right_side JSONB := left_side || jsonb_build_object('channel',8,'worker',gen_random_uuid(),'endpoint','127.0.0.1:8733');
    pos JSONB := '{"x":100,"y":-2000,"z":100,"yaw":0}';
    request JSONB := left_side || jsonb_build_object('character_id',person,'session_epoch','4','position',pos,
        'axis','y','direction',1,'generation','0','cut',7400,'recovery_limit',64);
    result JSONB;
    ack JSONB;
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(a,'walk-test');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch) VALUES(person,a,'VisitorWalk','Test',4);
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES('WalkCorridor',7,-500,-10000,500,0,0,-5000,100,true),
              ('WalkCorridor',8,-500,0,500,10000,0,5000,100,false);
    PERFORM pj_region_heartbeat(left_side);
    PERFORM pj_region_heartbeat(right_side);
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(person,'WalkCorridor',7,(left_side->>'worker')::UUID,4,pos);
    IF pj_region_approach(request)->>'status' IS DISTINCT FROM 'DISABLED' THEN RAISE EXCEPTION 'unconfigured expansion'; END IF;
    INSERT INTO pj_region_corridors(zone_id,receiver,donor,axis,direction,limit_cm,step_cm)
        VALUES('WalkCorridor',7,8,'y',1,1800,2000);
    IF pj_region_approach(request || '{"session_epoch":"3"}')->>'status' IS DISTINCT FROM 'STALE'
        OR pj_region_approach(request || '{"position":{"x":0,"y":1}}')->>'status' IS DISTINCT FROM 'OUTSIDE'
        OR pj_region_approach(request || jsonb_build_object('worker',gen_random_uuid()))->>'status' IS DISTINCT FROM 'STALE'
        OR pj_region_approach(request || '{"direction":-1}')->>'status' IS DISTINCT FROM 'DISABLED'
        THEN RAISE EXCEPTION 'invalid approach accepted'; END IF;
    result := pj_region_approach(request);
    IF result->>'status' IS DISTINCT FROM 'PENDING' OR pj_region_approach(request)->>'reason' IS DISTINCT FROM 'PENDING'
        THEN RAISE EXCEPTION 'approach or duplicate handling failed %',result; END IF;
    ack := jsonb_build_object('live_cut_id',result->>'cut_id','live_cut_ack','READY','population_seq','2');
    PERFORM pj_region_heartbeat(left_side || ack);
    IF (SELECT max_y FROM pj_world_regions WHERE zone_id='WalkCorridor' AND channel_id=7)<>0
        THEN RAISE EXCEPTION 'one-sided expansion'; END IF;
    PERFORM pj_region_heartbeat(right_side || ack);
    IF (SELECT count(*) FROM pj_world_regions WHERE zone_id='WalkCorridor' AND layout_generation=1
        AND ((channel_id=7 AND max_y=1800) OR (channel_id=8 AND min_y=1800)))<>2
        OR pj_region_approach(request)->>'status' IS DISTINCT FROM 'STALE'
        OR NOT EXISTS(SELECT FROM pj_region_sessions WHERE character_id=person AND session_epoch=4
            AND channel_id=7 AND worker=(left_side->>'worker')::UUID AND pending_ticket IS NULL)
        THEN RAISE EXCEPTION 'walk failed to retain single authority'; END IF;
END;
$$;
