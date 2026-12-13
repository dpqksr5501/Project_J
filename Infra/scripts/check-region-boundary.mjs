import assert from 'node:assert/strict';
import {readFile, readdir} from 'node:fs/promises';
import {pathToFileURL} from 'node:url';
import vm from 'node:vm';

const [entry] = process.argv.slice(2);
assert(entry, 'Pass a PGlite module entry');
const {PGlite} = await import(pathToFileURL(entry).href);
const db = new PGlite();
const migrations = new URL('../migrations/',import.meta.url);
const files = (await readdir(migrations)).filter(s=>/^\d+_.*\.sql$/.test(s)).sort();
for (const file of [...files, '029_region_boundary.sql','031_boundary_encounters.sql','033_region_engagement.sql']) {
    const text = await readFile(new URL(file,migrations),'utf8');
    await db.exec(text.replace(/^CREATE EXTENSION IF NOT EXISTS "pgcrypto";$/m,''));
}

const runtime = vm.createContext({});
vm.runInContext(await readFile(new URL('../nakama/modules/project_j_mmo.js',import.meta.url),'utf8'),runtime);
const enabled = {env:{PROJECT_J_REGION_BOUNDARY:'1'}};
const dto = {zone:'Edge',channel:1,worker:'821770a3-9525-41a4-a856-5a40bdf8e13e',seq:'9007199254740994',
    generation:'0',complete:true,actors:[{x:1,y:2,z:3,flags:1,secret:'strip',id:'never-public'}]};
const bridge = (ctx,body) => runtime.rpcWorldRegionBoundary(ctx,null,{
    binaryToString:bytes=>bytes.toString('utf8'),base64Decode:x=>Buffer.from(x,'base64'),
    sqlQuery:(sql,args)=>{
        assert.match(sql, body.combat_version === 1 ? /pj_region_boundary_combat\(/ : /pj_region_boundary\(/);
        const frame = JSON.parse(args[0]);
        assert.deepEqual(frame.actors,[{x:1,y:2,z:3,flags:1}]);
        assert.equal(frame.seq,dto.seq);
        return [{result:'{"status":"OK"}'}];
    }
},JSON.stringify({schema_version:1,payload_b64:Buffer.from(JSON.stringify(body)).toString('base64')}));
assert.equal(JSON.parse(bridge({},dto)).status,'DISABLED');
assert.throws(()=>bridge({...enabled,userId:dto.worker},dto),/runtime authentication/);
assert.throws(()=>bridge(enabled,{...dto,actors:Array(97).fill(dto.actors[0])}),/Invalid region frame/);
assert.throws(()=>bridge(enabled,{...dto,actors:[{x:1,y:2,z:3,flags:0}]}),/Invalid identifier/);
assert.equal(JSON.parse(bridge(enabled,dto)).status,'OK');
assert.equal(JSON.parse(bridge(enabled,{...dto,combat_version:1})).status,'OK');
{
    const call = (ctx, data) => runtime.rpcWorldRegionEngagement(ctx,null,
        {sqlQuery:(sql,args)=>{
            assert.match(sql,/pj_region_engagement\(/);
            const req = JSON.parse(args[0]);
            assert.equal(req.pvp,true);
            assert.deepEqual(req.actors,[{x:1,y:2,z:3,flags:1}]);
            return [{result:'{"status":"OK"}'}];
        }},JSON.stringify(data));
    const policy = {env:{PROJECT_J_REGION_BOUNDARY:'1',PROJECT_J_REGION_ENGAGEMENT:'1'}};
    assert.equal(JSON.parse(call(enabled,dto)).status,'DISABLED');
    assert.throws(()=>call({...policy,userId:dto.worker},dto),/runtime authentication/);
    assert.throws(()=>call(policy,dto),/Invalid engagement policy/);
    assert.equal(JSON.parse(call(policy,{...dto,pvp:true})).status,'OK');
}
{
    const command = {...dto,character_id:dto.worker,session_epoch:'3',action:'prepare',idempotency_key:dto.worker,
        position:{x:100,y:0,z:80,yaw:0}};
    const rpc = (ctx,payload)=>runtime.rpcWorldRegionTransfer(ctx,null,
        {sqlQuery:sql=>[{result:sql}]},JSON.stringify(payload));
    assert.match(rpc(enabled,command),/pj_region_transfer_coordinated\(/);
    assert.match(rpc({},command),/pj_region_transfer\(/);
    assert.match(rpc(enabled,{...command,action:'cancel',transfer_id:dto.worker}),/pj_region_transfer\(/);
}

await db.exec(`
DO $$
DECLARE
    u UUID := gen_random_uuid(); actor UUID := gen_random_uuid();
    w UUID := gen_random_uuid(); e UUID := gen_random_uuid();
    west JSONB; east JSONB; response JSONB; frame JSONB; recovery JSONB := '{"x":-150,"y":0,"z":0,"yaw":0}';
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(u,'boundary-player');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(actor,u,'Boundary','Test',3);
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES('Edge',1,-5000,-5000,0,5000,-150,0,0,TRUE),('Edge',2,0,-5000,5000,5000,150,0,0,FALSE);
    PERFORM pj_region_heartbeat(jsonb_build_object('zone','Edge','channel',1,'worker',w,'endpoint','127.0.0.1:7771',
        'population',1,'capacity',10,'draining',false,'region_version',1,'population_seq','1'));
    PERFORM pj_region_heartbeat(jsonb_build_object('zone','Edge','channel',2,'worker',e,'endpoint','127.0.0.1:7772',
        'population',0,'capacity',10,'draining',false,'region_version',1,'population_seq','1'));
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(actor,'Edge',1,w,3,recovery);
    frame := jsonb_build_object('id',actor,'epoch','3','x',125,'y',0,'z',0,'flags',0);
    west := jsonb_build_object('zone','Edge','channel',1,'worker',w,'seq','1','generation','0','complete',true,
        'actors',jsonb_build_array(frame));
    east := jsonb_build_object('zone','Edge','channel',2,'worker',e,'seq','1','generation','0','complete',true,
        'actors',jsonb_build_array(jsonb_build_object('x',950,'y',0,'z',0,'flags',3)));
    response := pj_region_boundary(west);
    IF response->>'status' IS DISTINCT FROM 'OK' OR response->'peers'<>'[]'::JSONB OR
        response#>>'{accepted,0,id}' IS DISTINCT FROM actor::TEXT THEN RAISE EXCEPTION 'first frame %',response; END IF;
    response := pj_region_boundary(east);
    IF response#>>'{peers,0,actors,0,x}' IS DISTINCT FROM '125'
        OR response#>'{peers,0,actors,0}' ? 'id' OR response#>'{peers,0,actors,0}' ? 'epoch'
        THEN RAISE EXCEPTION 'peer privacy %',response; END IF;
    response := pj_region_boundary(west||'{"seq":"3"}');
    IF response#>>'{peers,0,actors,0,flags}' IS DISTINCT FROM '3' OR (response#>>'{peers,0,ttl_ms}')::INT>1000
        THEN RAISE EXCEPTION 'NPC status %',response; END IF;
    IF pj_region_boundary(west||'{"seq":"2"}')->>'status' IS DISTINCT FROM 'STALE'
        OR pj_region_boundary(west||'{"seq":"4","generation":"1"}')->>'status' IS DISTINCT FROM 'STALE'
        OR pj_region_boundary(west||jsonb_build_object('worker',e))->>'status' IS DISTINCT FROM 'STALE'
        OR pj_region_boundary(jsonb_set(west,'{actors,0,x}','300'))->>'status' IS DISTINCT FROM 'INVALID'
        THEN RAISE EXCEPTION 'ordering or ownership'; END IF;
    IF NOT EXISTS (SELECT FROM pj_region_sessions WHERE character_id=actor AND worker=w AND channel_id=1
        AND session_epoch=3 AND position=recovery AND pending_ticket IS NULL) THEN RAISE EXCEPTION 'projection mutated owner'; END IF;
    UPDATE pj_region_sessions SET pending_ticket=gen_random_uuid() WHERE character_id=actor;
    response := pj_region_boundary(east||'{"seq":"2"}');
    IF response#>'{peers,0,actors}' IS DISTINCT FROM '[]'::JSONB
        OR response#>>'{peers,0,complete}' IS DISTINCT FROM 'false' THEN RAISE EXCEPTION 'transferring actor %',response; END IF;
    UPDATE pj_region_sessions SET pending_ticket=NULL WHERE character_id=actor;
    UPDATE pj_accounts SET status='SUSPENDED' WHERE account_id=u;
    response := pj_region_boundary(east||'{"seq":"3"}');
    IF response#>'{peers,0,actors}' IS DISTINCT FROM '[]'::JSONB THEN RAISE EXCEPTION 'suspended actor'; END IF;
    UPDATE pj_accounts SET status='ACTIVE' WHERE account_id=u;
    UPDATE pj_characters SET session_epoch=4 WHERE character_id=actor;
    response := pj_region_boundary(west||'{"seq":"4"}');
    IF response->'accepted' IS DISTINCT FROM '[]'::JSONB OR response->>'complete' IS DISTINCT FROM 'false'
        THEN RAISE EXCEPTION 'superseded player %',response; END IF;
    UPDATE pj_region_boundary_frames SET expires_at=clock_timestamp() WHERE zone_id='Edge' AND channel_id=2;
    IF pj_region_boundary(west||'{"seq":"5"}')->'peers' IS DISTINCT FROM '[]'::JSONB THEN RAISE EXCEPTION 'expired neighbor'; END IF;
    INSERT INTO pj_region_live_cuts(zone_id,cut_id,donor,receiver,donor_worker,receiver_worker,
        donor_before,receiver_before,donor_after,receiver_after,expires_at,state)
        VALUES('Edge',gen_random_uuid(),1,2,w,e,'{}','{}','{}','{}',clock_timestamp()+INTERVAL '1 second','PENDING');
    IF pj_region_boundary(west||'{"seq":"6"}')->>'status' IS DISTINCT FROM 'FROZEN'
        OR pj_region_boundary(east||'{"seq":"3"}')->>'status' IS DISTINCT FROM 'FROZEN'
        THEN RAISE EXCEPTION 'live cut freeze'; END IF;
    UPDATE pj_region_live_cuts SET state='CANCELLED' WHERE zone_id='Edge';
    response := pj_region_boundary(east||'{"seq":"4","complete":false}');
    IF response->>'status' IS DISTINCT FROM 'OK' OR response->>'complete' IS DISTINCT FROM 'false'
        THEN RAISE EXCEPTION 'partial frame enabled continuity'; END IF;
    UPDATE pj_world_channels SET draining=true WHERE zone_id='Edge' AND channel_id=2;
    IF pj_region_boundary(east||'{"seq":"5"}')->>'status' IS DISTINCT FROM 'STALE' THEN RAISE EXCEPTION 'drain'; END IF;
    UPDATE pj_world_channels SET draining=false,incarnation=gen_random_uuid() WHERE zone_id='Edge' AND channel_id=2;
    IF pj_region_boundary(west||'{"seq":"6"}')->'peers' IS DISTINCT FROM '[]'::JSONB THEN RAISE EXCEPTION 'old process'; END IF;
    -- A replacement starts at sequence 1. Its first snapshot must supersede
    -- the old incarnation, including a late packet with a much higher sequence.
    response := pj_region_boundary(jsonb_set(east, '{actors,0,x}', '625') ||
        jsonb_build_object('worker',(SELECT incarnation FROM pj_world_channels WHERE zone_id='Edge' AND channel_id=2)));
    IF response->>'status' IS DISTINCT FROM 'OK' OR response->>'complete' IS DISTINCT FROM 'true'
        THEN RAISE EXCEPTION 'replacement frame %',response; END IF;
    IF pj_region_boundary(east||'{"seq":"999999"}')->>'status' IS DISTINCT FROM 'STALE'
        THEN RAISE EXCEPTION 'retired worker superseded replacement'; END IF;
    response := pj_region_boundary(west||'{"seq":"7"}');
    IF response#>>'{peers,0,actors,0,x}' IS DISTINCT FROM '625' OR jsonb_array_length(response->'peers')<>1
        THEN RAISE EXCEPTION 'post-recovery neighbor %',response; END IF;
END;
$$;
`);
await db.exec(`
DO $$
DECLARE
    west UUID := gen_random_uuid(); east UUID := gen_random_uuid();
    a UUID := gen_random_uuid(); b UUID := gen_random_uuid();
    u UUID := gen_random_uuid(); v UUID := gen_random_uuid();
    key1 UUID := gen_random_uuid(); key2 UUID := gen_random_uuid();
    origin JSONB := '{"x":-150,"y":0,"z":80,"yaw":0}';
    dest JSONB := '{"x":125,"y":0,"z":80,"yaw":0}';
    home JSONB; away JSONB; outbound JSONB; inbound JSONB; exchange JSONB;
    r JSONB; issued JSONB; reply JSONB;
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(u,'combat-a'),(v,'combat-b');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(a,u,'CombatA','Test',1),(b,v,'CombatB','Test',1);
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES('CombatEdge',11,-5000,-5000,0,5000,-150,0,80,TRUE),('CombatEdge',12,0,-5000,5000,5000,125,0,80,FALSE);
    home := jsonb_build_object('zone','CombatEdge','channel',11,'worker',west,'endpoint','127.0.0.1:7791',
        'population',1,'capacity',10,'draining',false,'region_version',1,'population_seq','1');
    away := home||jsonb_build_object('channel',12,'worker',east,'endpoint','127.0.0.1:7792');
    PERFORM pj_region_heartbeat(home);
    PERFORM pj_region_heartbeat(away);
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(a,'CombatEdge',11,west,1,origin),(b,'CombatEdge',12,east,1,dest);
    outbound := home||jsonb_build_object('action','prepare','character_id',a,'session_epoch','1','position',dest);
    inbound := away||jsonb_build_object('action','prepare','character_id',b,'session_epoch','1','position',origin);
    exchange := away||'{"generation":"0","seq":"1","actors":[],"complete":true}';
    issued := pj_region_transfer_coordinated(key1,outbound);
    IF issued->>'status' IS DISTINCT FROM 'OK' OR pj_region_transfer_coordinated(key1,outbound)->>'ticket' IS DISTINCT FROM issued->>'ticket'
        THEN RAISE EXCEPTION 'first admission or replay %',issued; END IF;
    r := pj_region_boundary_combat(exchange);
    IF r->>'combat_version' IS DISTINCT FROM '1' OR r#>>'{arrivals,0,x}' IS DISTINCT FROM '125'
        OR (r#>>'{arrivals,0,ttl_ms}')::INT NOT BETWEEN 1 AND 800
        OR (r#>'{arrivals,0}') - ARRAY['x','y','z','ttl_ms'] <> '{}'::JSONB
        THEN RAISE EXCEPTION 'private inbound demand %',r; END IF;
    IF pj_region_transfer_coordinated(key2,inbound)->>'reason' IS DISTINCT FROM 'BOUNDARY_ARRIVAL'
        OR EXISTS (SELECT FROM pj_world_login_tickets WHERE character_id=b)
        THEN RAISE EXCEPTION 'opposing transfer split a fight'; END IF;
    IF pj_region_owner(a,'CombatEdge')<>11 OR pj_region_owner(b,'CombatEdge')<>12
        THEN RAISE EXCEPTION 'warming changed the committed owner'; END IF;
    UPDATE pj_world_channels SET draining=true WHERE zone_id='CombatEdge' AND channel_id=11;
    r := pj_region_boundary_combat(exchange||'{"seq":"2"}');
    IF r->'arrivals' IS DISTINCT FROM '[]'::JSONB THEN RAISE EXCEPTION 'draining source demand'; END IF;
    UPDATE pj_world_channels SET draining=false WHERE zone_id='CombatEdge' AND channel_id=11;
    PERFORM pj_region_transfer(key1,outbound||jsonb_build_object('action','cancel','transfer_id',key1));
    r := pj_region_boundary_combat(exchange||'{"seq":"3"}');
    IF r->'arrivals' IS DISTINCT FROM '[]'::JSONB THEN RAISE EXCEPTION 'cancel did not clear demand'; END IF;
    issued := pj_region_transfer_coordinated(key2,inbound);
    IF issued->>'status' IS DISTINCT FROM 'OK' THEN RAISE EXCEPTION 'opposite side remained blocked %',issued; END IF;
    UPDATE pj_world_login_tickets SET expires_at=clock_timestamp() WHERE ticket=(issued->>'ticket')::UUID;
    IF EXISTS (SELECT FROM pj_boundary_arrivals('CombatEdge',11,west,clock_timestamp()))
        THEN RAISE EXCEPTION 'expired ticket still active'; END IF;
    key1 := gen_random_uuid();
    issued := pj_region_transfer_coordinated(key1,outbound);
    IF issued->>'status' IS DISTINCT FROM 'OK' THEN RAISE EXCEPTION 'expiry did not release opposing transfer %',issued; END IF;
    reply := pj_redeem_region_login(away||jsonb_build_object('ticket',issued->>'ticket','population_seq','2'));
    IF reply->>'status' IS DISTINCT FROM 'OK' OR reply->>'epoch' IS DISTINCT FROM '2'
        OR pj_region_owner(a,'CombatEdge')<>12 OR pj_region_owner(b,'CombatEdge')<>12
        THEN RAISE EXCEPTION 'participants did not converge %',reply; END IF;
    r := pj_region_boundary_combat(exchange||'{"seq":"4"}');
    IF r->'arrivals' IS DISTINCT FROM '[]'::JSONB OR pj_region_transfer_coordinated(key1,outbound)->>'status' IS DISTINCT FROM 'CONFLICT'
        OR pj_redeem_region_login(away||jsonb_build_object('ticket',issued->>'ticket','population_seq','3'))->>'status'='OK'
        THEN RAISE EXCEPTION 'stale actor, replayed ticket or synthetic duplicate'; END IF;
    INSERT INTO pj_region_live_cuts(zone_id,cut_id,donor,receiver,donor_worker,receiver_worker,
        donor_before,receiver_before,donor_after,receiver_after,expires_at,state)
        VALUES('CombatEdge',gen_random_uuid(),11,12,west,east,'{}','{}','{}','{}',clock_timestamp()+INTERVAL '1 second','PENDING');
    IF pj_region_transfer_coordinated(gen_random_uuid(),inbound)->>'status' IS DISTINCT FROM 'FROZEN'
        OR pj_region_boundary_combat(exchange||'{"seq":"5"}')->>'status' IS DISTINCT FROM 'FROZEN'
        THEN RAISE EXCEPTION 'cut admitted a crossing'; END IF;
END;
$$;
`);
console.log('Field arrival privacy, opposing reservations, cancellation, expiry, atomic ownership and replay passed');
await db.exec(`
DO $$
DECLARE
    west UUID:=gen_random_uuid(); east UUID:=gen_random_uuid();
    a UUID:=gen_random_uuid(); b UUID:=gen_random_uuid();
    u UUID:=gen_random_uuid(); v UUID:=gen_random_uuid();
    l JSONB; r JSONB; resp JSONB; team UUID := gen_random_uuid();
    remote_id UUID:=gen_random_uuid(); remote_account UUID:=gen_random_uuid(); many JSONB;
    p JSONB:='{"x":-110,"y":140,"z":80,"yaw":0}';
    q JSONB:='{"x":35,"y":140,"z":80,"yaw":0}';
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(u,'meeting-a'),(v,'meeting-b');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(a,u,'MeetingA','Test',1),(b,v,'MeetingB','Test',1);
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES('Meet',3,-5000,-5000,0,5000,-100,0,80,TRUE),('Meet',4,0,-5000,5000,5000,100,0,80,FALSE);
    l := jsonb_build_object('zone','Meet','channel',3,'worker',west,'endpoint','127.0.0.1:7761',
        'population',1,'capacity',10,'draining',false,'region_version',1,'population_seq','1',
        'generation','0','seq','1','complete',true,'pvp',true,'actors',jsonb_build_array(p||jsonb_build_object('flags',0,'id',a,'epoch','1')));
    r := l||jsonb_build_object('channel',4,'worker',east,'endpoint','127.0.0.1:7762',
        'actors',jsonb_build_array(q||jsonb_build_object('flags',0,'id',b,'epoch','1')));
    PERFORM pj_region_heartbeat(l);
    PERFORM pj_region_heartbeat(r);
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(a,'Meet',3,west,1,p),(b,'Meet',4,east,1,q);
    PERFORM pj_region_engagement(l||'{"pvp":false}');
    IF pj_region_engagement(r)->'rallies' IS DISTINCT FROM '[]'::JSONB THEN RAISE EXCEPTION 'one-sided consent'; END IF;
    IF pj_region_engagement(l||'{"seq":"2"}')->'rallies' IS DISTINCT FROM '[]'::JSONB THEN RAISE EXCEPTION 'reverse initiation'; END IF;
    resp:=pj_region_engagement(r||'{"seq":"2"}');
    IF resp#>>'{rallies,0,id}' IS DISTINCT FROM b::TEXT OR resp#>>'{rallies,0,x}' IS DISTINCT FROM '-110'
        OR (resp#>>'{rallies,0,ttl_ms}')::INT NOT BETWEEN 1 AND 400 OR strpos(resp::TEXT,a::TEXT)>0
        OR EXISTS(SELECT FROM pj_world_login_tickets WHERE character_id IN (a,b))
        THEN RAISE EXCEPTION 'meeting privacy or authority %',resp; END IF;
    IF pj_region_engagement(r||'{"seq":"2"}')->>'status' IS DISTINCT FROM 'STALE' THEN RAISE EXCEPTION 'duplicate'; END IF;
    IF pj_region_engagement(jsonb_set(r,'{actors,0,z}','800')||'{"seq":"3"}')->'rallies' IS DISTINCT FROM '[]'::JSONB
        THEN RAISE EXCEPTION 'different floors'; END IF;
    INSERT INTO pj_parties(party_id,leader_id,revision) VALUES(team,a,2);
    INSERT INTO pj_party_members VALUES(a,team,1),(b,team,2);
    IF pj_region_engagement(r||'{"seq":"4"}')->'rallies' IS DISTINCT FROM '[]'::JSONB
        THEN RAISE EXCEPTION 'party protection'; END IF;
    DELETE FROM pj_party_members WHERE party_id=team AND character_id=b;
    IF pj_region_engagement(r||'{"seq":"5","complete":false}')->'rallies' IS DISTINCT FROM '[]'::JSONB
        THEN RAISE EXCEPTION 'partial source'; END IF;
    PERFORM pj_region_engagement(l||'{"seq":"3","complete":false}');
    IF pj_region_engagement(r||'{"seq":"6"}')->'rallies' IS DISTINCT FROM '[]'::JSONB
        THEN RAISE EXCEPTION 'partial target'; END IF;
    PERFORM pj_region_engagement(l||'{"seq":"4"}');
    IF pj_region_engagement(r||'{"seq":"7"}')#>>'{rallies,0,id}' IS DISTINCT FROM b::TEXT
        THEN RAISE EXCEPTION 'restored target'; END IF;
    UPDATE pj_characters SET session_epoch=2 WHERE character_id=a;
    IF pj_region_engagement(r||'{"seq":"8"}')->'rallies' IS DISTINCT FROM '[]'::JSONB
        THEN RAISE EXCEPTION 'retired remote source'; END IF;
    -- Ignore a nearer teammate but allow a third party exactly on the
    -- radius. Reject the far corner of the rectangular candidate window.
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(remote_account,'meeting-c');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(remote_id,remote_account,'MeetingC','Test',1);
    UPDATE pj_region_sessions SET session_epoch=2 WHERE character_id=a;
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(remote_id,'Meet',3,west,1,p||'{"x":-715}');
    many := jsonb_set(l,'{actors}',jsonb_build_array(
        p||jsonb_build_object('x',-715,'flags',0,'id',remote_id,'epoch','1'),
        p||jsonb_build_object('flags',0,'id',a,'epoch','2')));
    PERFORM pj_region_engagement(many||'{"seq":"5"}');
    resp := pj_region_engagement(r||'{"seq":"9"}');
    IF jsonb_array_length(resp->'rallies') IS DISTINCT FROM 1 OR resp#>>'{rallies,0,x}' IS DISTINCT FROM '-110'
        THEN RAISE EXCEPTION 'nearest of two %',resp; END IF;
    INSERT INTO pj_party_members VALUES(b,team,2);
    resp := pj_region_engagement(r||'{"seq":"10"}');
    IF jsonb_array_length(resp->'rallies') IS DISTINCT FROM 1 OR resp#>>'{rallies,0,x}' IS DISTINCT FROM '-715'
        OR strpos(resp::TEXT,remote_id::TEXT)>0 THEN RAISE EXCEPTION 'radius or privacy %',resp; END IF;
    resp := pj_region_engagement(jsonb_set(r,'{actors,0,y}','141')||'{"seq":"11"}');
    IF resp->'rallies' IS DISTINCT FROM '[]'::JSONB THEN RAISE EXCEPTION 'diagonal exceeds radius %',resp; END IF;
END;
$$;
`);
console.log('Boundary rendezvous opt-in, privacy, floors, retained identity and replay passed');
await db.close();
console.log('Region boundary exchange, privacy, epoch, ordering, expiry, AI flags, freeze and recovery passed');
