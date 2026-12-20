import assert from 'node:assert/strict';
import { readFile, readdir } from 'node:fs/promises';
import { pathToFileURL } from 'node:url';
import vm from 'node:vm';

const [packageEntry, testDataPath] = process.argv.slice(2);
assert(packageEntry && testDataPath, 'Pass the PGlite module entry and a fresh data directory');
const { PGlite } = await import(pathToFileURL(packageEntry).href);
let db = new PGlite(testDataPath);
const migrations = new URL('../migrations/', import.meta.url);
for (const filename of (await readdir(migrations)).filter(name => /^\d+_.+\.sql$/.test(name)).sort()) {
    const sql = await readFile(new URL(filename, migrations), 'utf8');
    // gen_random_uuid is provided by PostgreSQL core. The WASM fixture does not ship pgcrypto.
    await db.exec(sql.replace(/^CREATE EXTENSION IF NOT EXISTS "pgcrypto";$/m, ''));
}

const id = (n) => '21a00000-0000-0000-0000-' + n.toString(16).padStart(12, '0');
const [account, buyer, seller, item, listing, worker, instance] = [1, 2, 3, 4, 5, 6, 7].map(id);
const exec = (query, values) => db.query(query, values);
const result = async (query, values) => (await exec(query, values)).rows[0].result;
await exec('INSERT INTO pj_accounts(account_id) VALUES ($1)', [account]);
await exec("INSERT INTO pj_characters(character_id, account_id, char_name, class_id, session_epoch) VALUES ($1, $3, 'Buyer', 'Test', 5), ($2, $3, 'Seller', 'Test', 2)", [buyer, seller, account]);
await exec("INSERT INTO pj_inventory_items(item_instance_id, owner_character_id, owner_scope, definition_id) VALUES ($1, $2, 'AUCTION_ESCROW', 'TestItem')", [item, seller]);
await exec("INSERT INTO pj_auction_listings(listing_id, item_instance_id, seller_char_id, definition_id, buyout_price, expires_at) VALUES ($1, $2, $3, 'TestItem', 100, NOW() + INTERVAL '1 hour')", [listing, item, seller]);
await exec("INSERT INTO pj_currency_balances(owner_id, currency_code, balance) VALUES ($1, 'GOLD', 90)", [buyer]);

const buyout = (commandId, epoch = '5') => result('SELECT pj_auction_buyout($1, $2) AS result',
    [commandId, { listing_id: listing, buyer_char_id: buyer, expected_revision: '1', session_epoch: epoch }]);
assert.equal((await buyout(id(8), '4')).status, 'CONFLICT');
assert.equal((await buyout(id(8))).status, 'INSUFFICIENT_FUNDS');
assert.equal(await result('SELECT status AS result FROM pj_auction_listings WHERE listing_id = $1', [listing]), 'ACTIVE');
await exec("UPDATE pj_currency_balances SET balance = 130 WHERE owner_id = $1 AND currency_code = 'GOLD'", [buyer]);
// Inject a failure after the currency, ownership and listing update. The function statement must roll back everything.
await db.exec("ALTER TABLE pj_mail_messages ADD CONSTRAINT reject_test_auction_mail CHECK (subject_key <> 'MAIL_AUCTION_WON')");
await assert.rejects(buyout(id(8)), /reject_test_auction_mail/);
assert.equal(await result('SELECT balance::int AS result FROM pj_currency_balances WHERE owner_id = $1', [buyer]), 130);
assert.equal(await result('SELECT status AS result FROM pj_auction_listings WHERE listing_id = $1', [listing]), 'ACTIVE');
await db.exec('ALTER TABLE pj_mail_messages DROP CONSTRAINT reject_test_auction_mail');
assert.equal((await buyout(id(8))).status, 'COMMITTED');
assert.equal((await buyout(id(11))).status, 'CONFLICT');
assert.equal(await result('SELECT balance::int AS result FROM pj_currency_balances WHERE owner_id = $1', [buyer]), 30);
assert.equal(await result('SELECT sum(delta_amount)::int AS result FROM pj_ledger_entries', []), 0);
assert.equal(await result('SELECT count(*)::int AS result FROM pj_mail_messages', []), 2);
assert.equal(await result('SELECT owner_scope AS result FROM pj_inventory_items WHERE item_instance_id = $1', [item]), 'MAIL_ESCROW');

const profile = { character_id: buyer, session_epoch: '5', expected_revision: '1', level: 2, xp: '0',
    last_zone_id: 'TestZone', last_channel_id: 1, pos_x: 0, pos_y: 0, pos_z: 0, yaw: 0 };
const save = (intent, key = id(9)) => result('SELECT pj_save_profile($1, $2) AS result', [key, intent]);
assert.equal((await save(profile)).revision, '2');
assert.equal((await save({ ...profile, xp: '1' })).status, 'KEY_REUSED');
assert.equal((await save(profile, id(8))).status, 'KEY_REUSED');
assert.equal((await save(profile, id(10))).status, 'CONFLICT');

const dungeon = 'AuditMap';
const endpoint = 'dungeon.internal:7778';
const anchor = { zone_id: 'TestZone', channel_id: 1, location: [0, 100, 200], rotation: [0, 90, 0] };
const reservation = { dungeon_id: dungeon, requester_char_id: buyer, session_epoch: '5', lifetime_seconds: 600,
    members: { [buyer]: anchor, [seller]: anchor } };
const allocate = (instanceId, intent) => result('SELECT pj_dungeon_allocate($1, $2) AS result', [instanceId, intent]);
const status = (instanceId) => result('SELECT pj_dungeon_status($1) AS result', [instanceId]);
const acknowledge = (workerId, instanceId) => result('SELECT pj_dungeon_acknowledge($1, $2) AS result', [workerId, instanceId]);
const workerAdmission = (workerId) => result('SELECT pj_dungeon_worker_admission($1) AS result', [workerId]);
assert.equal((await allocate(instance, reservation)).status, 'UNAVAILABLE');
assert.equal(await result('SELECT pj_dungeon_heartbeat($1, $2, $3) AS result', [worker, endpoint, dungeon]), true);
const reserved = await allocate(instance, reservation);
assert.equal(reserved.status, 'RESERVED');
assert.equal(reserved.server_endpoint, null);
assert.equal((await allocate(id(12), reservation)).status, 'CONFLICT');
assert.equal((await allocate(instance, { ...reservation, lifetime_seconds: 300 })).status, 'KEY_REUSED');
assert.deepEqual((await result('SELECT pj_dungeon_worker_admission($1) AS result', [worker])).members[buyer], anchor);
assert.equal((await acknowledge(id(13), instance)).status, 'UNAVAILABLE');
assert.equal((await acknowledge(worker, instance)).server_endpoint, endpoint);
assert.equal((await acknowledge(worker, instance)).status, 'READY');

const reward = { gold: '500', items: [{ definition_id: 'TestReward', quantity: 2 }] };
const award = (intent) => result('SELECT pj_grant_boss_reward($1, $2, $3) AS result', [id(15), buyer, intent]);
await db.exec("ALTER TABLE pj_mail_messages ADD CONSTRAINT reject_test_gold_mail CHECK (attached_amount <> 500)");
await assert.rejects(award(reward), /reject_test_gold_mail/);
assert.equal(await result("SELECT count(*)::int AS result FROM pj_inventory_items WHERE definition_id = 'TestReward'", []), 0);
await db.exec('ALTER TABLE pj_mail_messages DROP CONSTRAINT reject_test_gold_mail');
const published = await award(reward);
assert.equal(published.status, 'COMMITTED');
assert.equal(published.mail_ids.length, 2);
assert.equal((await award({ ...reward, gold: '501' })).status, 'KEY_REUSED');

const claim = (key, mail, character = buyer, epoch = '5') => result('SELECT pj_claim_mail($1, $2) AS result',
    [key, { mail_id: mail, character_id: character, session_epoch: epoch }]);
const auctionWon = await result("SELECT mail_id AS result FROM pj_mail_messages WHERE subject_key = 'MAIL_AUCTION_WON'", []);
const auctionSold = await result("SELECT mail_id AS result FROM pj_mail_messages WHERE subject_key = 'MAIL_AUCTION_SOLD'", []);
await exec('UPDATE pj_characters SET inventory_capacity = 1 WHERE character_id = $1', [buyer]);
assert.equal((await claim(id(16), auctionWon, seller, '2')).status, 'CONFLICT');
assert.equal((await claim(id(16), auctionWon, buyer, '4')).status, 'CONFLICT');
const itemClaim = await claim(id(16), auctionWon);
assert.equal(itemClaim.status, 'COMMITTED');
assert.equal(itemClaim.item_instance_id, item);
assert.equal(itemClaim.slot_index, 0);
assert.equal((await claim(id(17), published.mail_ids[0])).status, 'INVENTORY_FULL');
assert.equal(await result('SELECT claimed_at AS result FROM pj_mail_messages WHERE mail_id = $1', [published.mail_ids[0]]), null);
await exec('UPDATE pj_characters SET inventory_capacity = 2 WHERE character_id = $1', [buyer]);
const rewardItem = await claim(id(17), published.mail_ids[0]);
assert.equal(rewardItem.quantity, 2);
assert.equal(rewardItem.slot_index, 1);
assert.equal((await claim(id(18), published.mail_ids[1])).currency_balance, '530');
assert.equal((await claim(id(19), auctionSold, seller, '2')).currency_balance, '95');
assert.equal(await result('SELECT sum(delta_amount)::int AS result FROM pj_ledger_entries', []), 0);
assert.equal(await result("SELECT balance::text AS result FROM pj_currency_balances WHERE owner_id = '00000003-0000-0000-0000-000000000003'", []), '0');

// Reopen the same backing files. The receipt, ownership and return anchor are all durable.
await db.close();
db = new PGlite(testDataPath);
assert.equal((await buyout(id(8))).status, 'REPLAYED');
assert.equal((await buyout(id(8), '4')).status, 'KEY_REUSED');
assert.equal((await save(profile)).receipt.revision, '2');
assert.equal(await result('SELECT count(*)::int AS result FROM pj_mail_messages', []), 4);
assert.deepEqual((await award(reward)).receipt.mail_ids, published.mail_ids);
assert.deepEqual((await claim(id(17), published.mail_ids[0])).receipt, rewardItem);
assert.equal((await claim(id(20), published.mail_ids[0])).status, 'CONFLICT');
assert.equal(await result('SELECT owner_scope AS result FROM pj_inventory_items WHERE item_instance_id = $1', [rewardItem.item_instance_id]), 'CHAR_INV');
assert.deepEqual(await result('SELECT return_anchor AS result FROM pj_dungeon_members WHERE instance_id = $1 AND character_id = $2',
    [instance, buyer]), anchor);
await exec("UPDATE pj_dungeon_workers SET leased_until = NOW() - INTERVAL '1 second' WHERE incarnation = $1", [worker]);
assert.equal((await status(instance)).status, 'UNAVAILABLE');
const replacementWorker = id(14);
assert.equal(await result('SELECT pj_dungeon_heartbeat($1, $2, $3) AS result', [replacementWorker, endpoint, dungeon]), true);
assert.equal((await acknowledge(worker, instance)).status, 'UNAVAILABLE');
assert.equal((await allocate(id(12), reservation)).status, 'RESERVED');
const principal = 'nakama:' + id(40);
const worldLease = { zone: 'TestZone', channel: 2, worker: id(41), endpoint: '127.0.0.1:7792', population: 0, capacity: 220, draining: false };
const pingWorld = (lease) => result('SELECT pj_world_channel_heartbeat($1) AS result', [lease]);
const worldLogin = (who) => result('SELECT pj_issue_world_login($1, $2, $3, $4) AS result', [who, buyer, worldLease.zone, worldLease.channel]);
const redeemWorld = (token, extra = {}) => result('SELECT pj_redeem_world_login_with_social($1) AS result', [{
    ticket: token, zone: worldLease.zone, channel: worldLease.channel, worker: worldLease.worker, ...extra }]);
await exec('UPDATE pj_accounts SET external_sub = $1 WHERE account_id = $2', [principal, account]);
assert.equal((await pingWorld(worldLease)).status, 'OK');
assert.equal((await pingWorld({ ...worldLease, worker: id(42) })).status, 'CONFLICT');
assert.equal((await worldLogin('nakama:' + id(43))).status, 'CONFLICT');
await exec("INSERT INTO pj_inventory_items(item_instance_id, owner_character_id, owner_scope, definition_id) VALUES ($1, $2, 'CHAR_EQUIP', 'ExistingEquipment')", [id(49), buyer]);
let login = await worldLogin(principal);
assert.equal((await redeemWorld(login.ticket, { worker: id(42) })).status, 'CONFLICT');
await exec("UPDATE pj_world_channels SET leased_until = NOW() - INTERVAL '1 second' WHERE zone_id = $1 AND channel_id = $2",
    [worldLease.zone, worldLease.channel]);
assert.equal((await worldLogin(principal)).status, 'UNAVAILABLE');
assert.equal((await redeemWorld(login.ticket)).reason, 'CHANNEL_INACTIVE');
worldLease.worker = id(42);
assert.equal((await pingWorld(worldLease)).status, 'OK');
assert.equal((await redeemWorld(login.ticket)).reason, 'TICKET_OUTSIDE_LEASE');
login = await worldLogin(principal);
const loggedIn = await redeemWorld(login.ticket);
assert.equal(loggedIn.status, 'OK');
assert.equal(loggedIn.epoch, '6');
assert.deepEqual(loggedIn.blocked_characters, []);
const setBlock = (owner, epoch, rev, target, enabled) => result('SELECT pj_set_chat_block($1,$2,$3,$4,$5) AS result',
    [owner, epoch, rev, target, enabled]);
await exec("INSERT INTO pj_social_relations(owner_char_id,target_char_id,relation_type) VALUES($1,$2,'FRIEND_PENDING'),($2,$1,'FRIEND')", [buyer, seller]);
assert.equal((await setBlock(buyer, '5', '1', seller, true)).status, 'STALE_SESSION');
const mute = await setBlock(buyer, '6', '1', seller, true);
assert.deepEqual(mute.blocked_characters, [seller]);
assert.equal(mute.block_revision, '2');
assert.equal(await result('SELECT count(*)::int AS result FROM pj_social_relations WHERE owner_char_id=$1 AND target_char_id=$2', [seller,buyer]), 0);
assert.equal((await setBlock(buyer, '6', '1', seller, false)).status, 'CONFLICT');
assert.deepEqual((await setBlock(buyer, '6', '2', seller, false)).blocked_characters, []);
assert.equal((await setBlock(buyer, '6', '3', seller, true)).status, 'OK');
assert.deepEqual(loggedIn.items.map((row) => row.id).sort(), [item, rewardItem.item_instance_id].sort());
assert.equal((await redeemWorld(login.ticket)).status, 'CONFLICT');
assert.equal((await result('SELECT pj_online_inventory($1, $2) AS result', [buyer, '5'])).status, 'CONFLICT');
const returnProof = { return_nonce: id(44), return_expires: Date.now() / 1000 + 55, return_character: buyer };
login = await worldLogin(principal);
assert.equal((await redeemWorld(login.ticket, { ...returnProof, return_character: seller })).status, 'CONFLICT');
const returnedWithSocial = await redeemWorld(login.ticket, returnProof);
assert.equal(returnedWithSocial.status, 'OK');
assert.deepEqual(returnedWithSocial.blocked_characters, [seller]);
await db.close();
db = new PGlite(testDataPath);
assert.equal((await pingWorld(worldLease)).status, 'OK');
login = await worldLogin(principal);
assert.equal((await redeemWorld(login.ticket, returnProof)).status, 'CONFLICT');
assert.equal((await redeemWorld(login.ticket)).epoch, '8');
await exec('UPDATE pj_characters SET inventory_capacity = 4 WHERE character_id = $1', [buyer]);
const editBag = (key, edit) => result('SELECT pj_online_bag_edit($1, $2) AS result', [key,
    { character_id: buyer, session_epoch: '8', ...edit }]);
const split = { edit: 'split', source: rewardItem.item_instance_id, source_count: 2, source_order: 1, amount: 1, max_stack: 12 };
assert.equal((await editBag(id(45), { ...split, source_count: 6 })).status, 'CONFLICT');
const splitResult = await editBag(id(45), split);
assert.equal(splitResult.status, 'COMMITTED');
const newStack = splitResult.items.find((row) => row.order === 2);
assert.equal(newStack.count, 1);
assert.equal((await editBag(id(45), split)).status, 'REPLAYED');
assert.equal((await editBag(id(46), { edit: 'merge', source: newStack.id, source_count: 1, source_order: 2,
    target: rewardItem.item_instance_id, target_count: 1, target_order: 1, amount: 1, max_stack: 12 })).status, 'COMMITTED');
assert.equal((await editBag(id(47), { edit: 'swap', source: item, source_count: 1, source_order: 0,
    target: rewardItem.item_instance_id, target_count: 2, target_order: 1 })).items.find((row) => row.id === item).order, 1);
const consumed = await editBag(id(48), { edit: 'use', source: rewardItem.item_instance_id });
assert.equal(consumed.items.find((row) => row.id === rewardItem.item_instance_id).count, 1);
assert.equal((await editBag(id(48), { edit: 'use', source: rewardItem.item_instance_id })).items.find((row) => row.id === rewardItem.item_instance_id).count, 1);
const equipment = (key, intent) => result('SELECT pj_online_equipment_edit($1, $2) AS result', [key,
    { character_id: buyer, session_epoch: '8', definition: 'TestItem', version: 1, slot: 1, ...intent }]);
const equip = { item, equip: true };
assert.equal((await equipment(id(50), equip)).items.find(row => row.id === item).equipped_slot, 1);
assert.equal((await equipment(id(50), { ...equip, expected_slot_item: item })).status, 'REPLAYED');
assert.equal((await editBag(id(51), { edit: 'use', source: item })).status, 'CONFLICT');
assert.equal((await equipment(id(52), { item, equip: false, slot: 2 })).status, 'CONFLICT');
assert.equal((await equipment(id(52), { item, equip: false })).items.find(row => row.id === item).equipped_slot, 0);

const getBag = (epoch = '8') => result('SELECT pj_online_inventory($1, $2) AS result', [buyer, epoch]);
const objective = (reply, name) => reply.quests[0].objectives.find(goal => goal.id === name).count;
const questRow = { id: 'testcraft', count: 0, tracked: true, definition_version: 1, objectives: [
    { id: 'instant', count: 0, required: 3, recipe: 'InstantRecipe', version: 1 },
    { id: 'timed', count: 0, required: 3, recipe: 'TimedRecipe', version: 1 },
    { id: 'dungeon', count: 0, required: 1, event: 'Clear_Test_Dungeon' },
    { id: 'gather', count: 0, required: 3, gather: 'TestMaterial', version: 1 },
] };
const questIntent = { character_id: buyer, session_epoch: '8', kind: 'accept', quest: 'testcraft', row: questRow };
const editQuest = (key, intent) => result('SELECT pj_online_quest_edit($1, $2) AS result', [key, intent]);
assert.equal((await editQuest(id(68), questIntent)).status, 'COMMITTED');
assert.equal((await editQuest(id(68), questIntent)).status, 'REPLAYED');
const craft = (key, intent) => result('SELECT pj_online_craft_commit($1, $2) AS result', [key,
    { character_id: buyer, session_epoch: '8', ...intent }]);
const source = rewardItem.item_instance_id;
const sourceRow = (await getBag()).items.find(row => row.id === source);
const editItem = (row, change) => ({ id: row.id, definition: row.definition, version: row.version,
    count: row.count, level: row.level, bag_order: row.order, escrow: false, ...change });
const gather = { kind: 'gather', gather_item: 'TestMaterial', gather_version: 1, gather_count: 1,
    expected_revision: (await getBag()).inventory_revision,
    changes: [editItem({ id: id(69), definition: 'TestMaterial', version: 1, count: 1, level: 1, order: 3 }, {})] };
assert.equal(objective(await craft(id(70), gather), 'gather'), 1);
assert.equal(objective(await craft(id(70), gather), 'gather'), 1);
const genericProgress = { character_id: buyer, session_epoch: '8', kind: 'progress',
    changes: [{ row: questRow, deltas: [{ id: 'gather', amount: 1 }] }] };
assert.equal(objective(await editQuest(id(71), genericProgress), 'gather'), 2);
assert.equal(objective(await editQuest(id(71), genericProgress), 'gather'), 2);
const jobId = id(53);
const ticks = () => (BigInt(Date.now()) * 10000n + 621355968000000000n);
const startTicks = ticks();
const terms = { recipe: 'TimedRecipe', recipe_version: 1, batches: 1, rules: 'a'.repeat(40),
    started_ticks: startTicks.toString(), due_ticks: (startTicks + 300000000n).toString(),
    outputs: [{ definition: 'Result', version: 1, level: 1, count: 1, max_stack: 10 }] };
const start = { kind: 'start', job_id: jobId, expected_revision: (await getBag()).inventory_revision, job_terms: terms,
    recipe: terms.recipe, recipe_version: 1, batches: 1, rules: terms.rules, changes: [editItem(sourceRow, { escrow: true })] };
assert.equal((await craft(jobId, { ...start, expected_revision: '1' })).status, 'STALE');
const started = await craft(jobId, start);
assert.equal(started.status, 'COMMITTED');
assert.equal(objective(started, 'timed'), 0);
assert.equal(started.items.some(row => row.id === source), false);
assert.deepEqual(started.crafting_jobs[0].escrow.map(row => [row.id, row.scope]), [[source, 'CRAFT_ESCROW']]);
assert.equal((await craft(jobId, { ...start, job_terms: { ...terms, due_ticks: '42' } })).status, 'REPLAYED');
assert.equal((await editBag(id(54), { edit: 'use', source })).status, 'CONFLICT');
assert.equal((await craft(id(55), { kind: 'collect', job_id: jobId, expected_revision: started.inventory_revision, changes: [] })).status, 'CONFLICT');
assert.equal((await craft(id(56), { kind: 'cancel', job_id: jobId, expected_revision: started.inventory_revision,
    changes: [editItem(sourceRow, { count: 2 })] })).status, 'CONFLICT');
assert.equal((await getBag()).crafting_jobs.length, 1);
await db.close();
db = new PGlite(testDataPath);
const cancelled = await craft(id(56), { kind: 'cancel', job_id: jobId, expected_revision: started.inventory_revision,
    changes: [editItem(sourceRow, {})] });
assert.equal(cancelled.status, 'COMMITTED');
assert.equal(objective(cancelled, 'timed'), 0);
assert.equal(cancelled.crafting_jobs.length, 0);
assert.equal(cancelled.items.find(row => row.id === source).count, 1);
const nextJob = id(57);
const startedAgain = await craft(nextJob, { ...start, job_id: nextJob, expected_revision: cancelled.inventory_revision });
assert.equal(startedAgain.status, 'COMMITTED');
await exec('UPDATE pj_online_craft_jobs SET due_ticks = $1 WHERE job_id = $2', [(ticks() - 1n).toString(), nextJob]);
const product = editItem({ id: id(58), definition: 'Result', version: 1, count: 1, level: 1, order: sourceRow.order }, {});
const collected = await craft(id(59), { kind: 'collect', job_id: nextJob, expected_revision: startedAgain.inventory_revision, changes: [product] });
assert.equal(collected.status, 'COMMITTED');
assert.equal(objective(collected, 'timed'), 1);
assert.equal(collected.crafting_jobs.length, 0);
assert.equal(await result('SELECT owner_scope AS result FROM pj_inventory_items WHERE item_instance_id = $1', [source]), 'DESTROYED');
assert.equal(collected.items.find(row => row.id === product.id).count, 1);
const immediate = { kind: 'craft', recipe: 'InstantRecipe', recipe_version: 1, rules: terms.rules, batches: 1,
    expected_revision: collected.inventory_revision, changes: [{ ...product, count: 0 }, { ...product, id: id(60) }] };
assert.equal((await craft(id(61), immediate)).status, 'COMMITTED');
assert.equal((await craft(id(61), { ...immediate, changes: [{ ...product, id: id(62) }] })).status, 'REPLAYED');
assert.equal((await getBag()).items.some(row => row.id === id(62)), false);
assert.equal(objective(await getBag(), 'instant'), 1);

const dungeonWorker = id(63);
const instanceRoute = id(64);
const dungeonLease = { ...worldLease, channel: 3, worker: dungeonWorker, endpoint: '127.0.0.1:7793', is_dungeon: true };
assert.equal((await pingWorld(dungeonLease)).status, 'OK');
assert.equal((await result('SELECT pj_world_channel_list($1) AS result', [worldLease.zone])).channels.some(row => row.channel_id === 3), false);
assert.equal(await result('SELECT pj_dungeon_heartbeat($1, $2, $3) AS result', [dungeonWorker, dungeonLease.endpoint, 'GatewayDungeon']), true);
const dungeonLogin = () => result('SELECT pj_issue_world_login($1, $2, $3, $4) AS result', [principal, buyer, worldLease.zone, 3]);
await exec("UPDATE pj_dungeon_instances SET expires_at = NOW() - INTERVAL '1 second' WHERE instance_id = $1", [id(12)]);
const dungeonIntent = { ...reservation, dungeon_id: 'GatewayDungeon', session_epoch: '8',
    members: { [buyer]: { ...anchor, session_epoch: '8' } } };
assert.equal((await dungeonLogin()).status, 'UNAVAILABLE');
assert.equal((await allocate(instanceRoute, { ...dungeonIntent,
    members: { [buyer]: { ...anchor, session_epoch: '8' }, [seller]: { ...anchor, session_epoch: '1' } } })).status, 'CONFLICT');
const abandoned = id(67);
assert.equal((await allocate(abandoned, dungeonIntent)).status, 'RESERVED');
assert.equal((await acknowledge(dungeonWorker, abandoned)).status, 'READY');
const abandonedTicket = await dungeonLogin();
await exec("UPDATE pj_dungeon_instances SET join_until = NOW() - INTERVAL '1 second' WHERE instance_id = $1", [abandoned]);
assert.equal((await dungeonLogin()).status, 'UNAVAILABLE');
assert.equal((await result('SELECT pj_redeem_world_login($1) AS result', [{ ticket: abandonedTicket.ticket,
    zone: dungeonLease.zone, channel: 3, worker: dungeonWorker, return_character: buyer, dungeon_instance: abandoned }])).status, 'CONFLICT');
assert.equal((await allocate(instanceRoute, dungeonIntent)).status, 'RESERVED');
assert.equal((await dungeonLogin()).status, 'UNAVAILABLE');
assert.equal((await workerAdmission(dungeonWorker)).instance_id, instanceRoute);
assert.equal((await acknowledge(dungeonWorker, instanceRoute)).status, 'READY');
const dungeonTicket = await dungeonLogin();
const redeemDungeon = (proof) => result('SELECT pj_redeem_world_login($1) AS result', [{ ticket: dungeonTicket.ticket,
    zone: dungeonLease.zone, channel: 3, worker: dungeonWorker, return_character: buyer, ...proof }]);
assert.equal((await redeemDungeon({})).status, 'CONFLICT');
assert.equal((await redeemDungeon({ dungeon_instance: id(65) })).status, 'CONFLICT');
assert.equal((await redeemDungeon({ dungeon_instance: instanceRoute })).epoch, '9');
const finalReturn = await worldLogin(principal);
const finalProof = { return_nonce: id(66), return_expires: Date.now() / 1000 + 55, return_character: buyer, return_instance: instanceRoute };
assert.equal((await redeemWorld(finalReturn.ticket, finalProof)).reason, 'DUNGEON_NOT_CLEARED');
const clearDungeon = (workerId, details) => result('SELECT pj_dungeon_clear($1,$2,$3) AS result', [workerId, instanceRoute, details]);
const clear = { rewards: { [buyer]: { gold: '0', items: [{ definition_id: 'DungeonLoot', definition_version: 2, quantity: 1 }] } }, quest_event: 'Clear_Test_Dungeon' };
assert.equal((await clearDungeon(worldLease.worker, clear)).status, 'CONFLICT');
assert.equal((await clearDungeon(dungeonWorker, { ...clear, rewards: { [seller]: clear.rewards[buyer] } })).status, 'CONFLICT');
assert.equal((await clearDungeon(dungeonWorker, clear)).status, 'COMMITTED');
assert.equal((await clearDungeon(dungeonWorker, clear)).status, 'REPLAYED');
assert.equal(await result('SELECT count(*)::int AS result FROM pj_boss_reward_receipts WHERE defeat_id = $1', [instanceRoute]), 1);
assert.equal(await result("SELECT count(*)::int AS result FROM pj_mail_messages WHERE recipient_char_id = $1 AND subject_key = 'MAIL_DUNGEON_CLEAR'", [buyer]), 1);
assert.equal(await result("SELECT definition_version AS result FROM pj_inventory_items WHERE definition_id = 'DungeonLoot'", []), 2);
const returned = await redeemWorld(finalReturn.ticket, finalProof);
assert.equal(returned.epoch, '10');
assert.equal(objective(returned, 'dungeon'), 1);
assert.equal(objective(returned, 'instant'), 1);
assert.equal((await status(instanceRoute)).status, 'UNAVAILABLE');
assert.equal((await workerAdmission(dungeonWorker)).status, 'UNAVAILABLE');
// Exercise the 010 commands through their persisted state, including rejected requests and replay.
const dungeonGoldDefeat = id(80);
const grantDungeon = (intent) => result('SELECT pj_grant_boss_reward($1, $2, $3) AS result',
    [dungeonGoldDefeat, buyer, intent]);
const dungeonReward = { source: 'dungeon', gold: '250', items: [{ definition_id: 'DungeonLoot', quantity: 1, definition_version: 7 }] };
assert.equal((await grantDungeon({ ...dungeonReward, items: [{ ...dungeonReward.items[0], definition_version: 0 }] })).status, 'INVALID');
assert.equal(await result('SELECT count(*)::int AS result FROM pj_boss_reward_receipts WHERE defeat_id = $1', [dungeonGoldDefeat]), 0);
const dungeonGoldGrant = await grantDungeon(dungeonReward);
assert.equal(dungeonGoldGrant.status, 'COMMITTED');
assert.equal(dungeonGoldGrant.mail_ids.length, 2);
assert.equal(await result('SELECT i.definition_version AS result FROM pj_inventory_items i JOIN pj_mail_messages m ON m.attached_item_id = i.item_instance_id WHERE m.mail_id = $1', [dungeonGoldGrant.mail_ids[0]]), 7);
assert.equal((await grantDungeon(dungeonReward)).status, 'REPLAYED');
assert.equal((await grantDungeon({ ...dungeonReward, gold: '251' })).status, 'KEY_REUSED');
const goldClaim = { mail_id: dungeonGoldGrant.mail_ids[1], character_id: buyer, session_epoch: returned.epoch, bag_capacity: 120 };
const claimGold = (key, request = goldClaim) => result('SELECT pj_claim_mail($1, $2) AS result', [key, request]);
assert.equal((await claimGold(id(81), { ...goldClaim, mail_id: null })).status, 'INVALID');
assert.equal((await claimGold(id(81), { ...goldClaim, session_epoch: '9' })).status, 'CONFLICT');
const claimedDungeonGold = await claimGold(id(81));
assert.equal(claimedDungeonGold.status, 'COMMITTED');
assert.equal(Number(claimedDungeonGold.amount), 250);
assert.equal((await claimGold(id(81))).status, 'REPLAYED');
assert.equal((await claimGold(id(83))).status, 'CONFLICT');
assert.equal(await result("SELECT count(*)::int AS result FROM pj_ledger_entries e JOIN pj_ledger_transactions t USING (tx_id) WHERE t.idempotency_key = $1 AND e.account_id = '00000001-0000-0000-0000-000000000001' AND e.delta_amount = -250", [id(81)]), 1);
assert.equal(await result('SELECT sum(delta_amount)::int AS result FROM pj_ledger_entries', []), 0);
const questClaim = { character_id: buyer, session_epoch: returned.epoch, kind: 'claim', quest: questRow.id,
    definition_version: 1, expected_profile_revision: returned.profile_revision, reward_level: returned.level, reward_xp: returned.xp, reward_items: [] };
assert.equal((await editQuest(id(82), { ...questClaim, quest: 'Q_Missing' })).status, 'STALE');
assert.equal((await editQuest(id(82), questClaim)).status, 'STALE');
const completeQuest = { character_id: buyer, session_epoch: returned.epoch, kind: 'progress',
    changes: [{ row: questRow, deltas: [{ id: 'instant', amount: 3 }, { id: 'timed', amount: 3 }, { id: 'gather', amount: 3 }] }] };
assert.equal((await editQuest(id(84), completeQuest)).status, 'COMMITTED');
assert.equal((await editQuest(id(82), questClaim)).status, 'COMMITTED');
assert.equal((await editQuest(id(82), questClaim)).status, 'REPLAYED');
assert.equal((await editQuest(id(85), questClaim)).status, 'STALE');
assert.equal(await result('SELECT state AS result FROM pj_quest_states WHERE character_id = $1 AND quest_id = $2', [buyer, questRow.id]), 'CLAIMED');
await exec("INSERT INTO pj_idempotency_receipts(idempotency_key, operation, status_code, created_at, expires_at) VALUES ($1,'maintenance_fixture',200,NOW()-INTERVAL '8 days',NOW()-INTERVAL '1 day'),($2,'maintenance_fixture',200,NOW()-INTERVAL '8 days',NOW()+INTERVAL '1 day')", [id(86), id(87)]);
await exec("INSERT INTO pj_return_ticket_consumptions(nonce, expires_at) VALUES ($1,NOW()-INTERVAL '2 hours'),($2,NOW()+INTERVAL '1 hour')", [id(88), id(89)]);
await exec("INSERT INTO pj_world_login_tickets(ticket, character_id, zone_id, channel_id, incarnation, expires_at) VALUES ($1,$3,'sweep_old',1,$4,NOW()-INTERVAL '2 hours'),($2,$3,'sweep_current',1,$4,NOW()+INTERVAL '1 hour')", [id(90), id(91), buyer, id(92)]);
assert.equal((await result("SELECT pj_maintenance_sweep(INTERVAL '-1 seconds') AS result", [])).status, 'INVALID');
assert.equal(await result('SELECT count(*)::int AS result FROM pj_idempotency_receipts WHERE idempotency_key = $1', [id(86)]), 1);
const sweepRes = await result('SELECT pj_maintenance_sweep() AS result', []);
assert.equal(sweepRes.status, 'OK');
assert.ok(sweepRes.pruned_receipts >= 1 && sweepRes.pruned_tickets >= 1 && sweepRes.pruned_returns >= 1);
assert.equal(await result('SELECT count(*)::int AS result FROM pj_idempotency_receipts WHERE idempotency_key = $1', [id(87)]), 1);
assert.equal(await result('SELECT count(*)::int AS result FROM pj_world_login_tickets WHERE ticket = $1', [id(91)]), 1);
assert.equal(await result('SELECT count(*)::int AS result FROM pj_return_ticket_consumptions WHERE nonce = $1', [id(89)]), 1);
assert.deepEqual(await result('SELECT pj_maintenance_sweep() AS result', []),
    { status: 'OK', pruned_receipts: 0, pruned_tickets: 0, pruned_returns: 0 });
const sandbox = vm.createContext({});
vm.runInContext(await readFile(new URL('../nakama/modules/project_j_mmo.js', import.meta.url), 'utf8'), sandbox);
assert.throws(() => sandbox.rpcAuctionBuyout({ userId: buyer }, null, {}, '{}'), /requires runtime authentication/);
assert.throws(() => sandbox.rpcWorldEquipmentEdit({ userId: buyer }, null, {}, '{}'), /requires runtime authentication/);
assert.throws(() => sandbox.rpcWorldCraftCommit({ userId: buyer }, null, {}, '{}'), /requires runtime authentication/);
assert.throws(() => sandbox.rpcWorldQuestEdit({ userId: buyer }, null, {}, JSON.stringify(questClaim)), /requires runtime authentication/);
const wirePayload = Buffer.from(JSON.stringify(profile), 'utf8').toString('base64');
const wrappedResult = sandbox.rpcSaveProfile({}, null, {
    binaryToString: (bytes) => bytes.toString('utf8'),
    base64Decode: (data) => Buffer.from(data, 'base64'),
    sqlQuery: (sql, values) => {
        assert(sql.includes('pj_save_profile'));
        assert.equal(values[0], id(9));
        assert.deepEqual(JSON.parse(values[1]), profile);
        return [{ result: '{"status":"COMMITTED"}' }];
    }
}, JSON.stringify({ idempotency_key: id(9), schema_version: 1, payload_b64: wirePayload }));
assert.deepEqual(JSON.parse(wrappedResult), { status: 'COMMITTED' });

// Run the actual Nakama reward RPC's conversion, then execute exactly the
// statement and bound parameters it supplied, against the migrated SQL store.
const bossIntent = {
    defeat_id: id(8192), character_id: buyer, gold: '25',
    items: [{ definition_id: 'Wave3Loot', definition_version: 2, quantity: 2 }],
};
const rewardKey = id(8193);
function decodeRewardCommand(requestId, intent = bossIntent) {
    let command;
    const response = sandbox.rpcBossReward({}, null, {
        binaryToString: (bytes) => bytes.toString('utf8'),
        base64Decode: (data) => Buffer.from(data, 'base64'),
        sqlQuery: (sql, values) => {
            command = { sql, values: [...values] };
            return [{ result: '{}' }];
        },
    }, JSON.stringify({
        request_id: requestId, idempotency_key: rewardKey, schema_version: 1,
        payload_b64: Buffer.from(JSON.stringify(intent), 'utf8').toString('base64'),
    }));
    assert.equal(response, '{}');
    return command;
}
const rewardCommand = decodeRewardCommand(id(8194));
assert.deepEqual(rewardCommand.values.slice(0, 2), [bossIntent.defeat_id, buyer]);
assert.deepEqual(JSON.parse(rewardCommand.values[2]).items, bossIntent.items);
const legacyRewardCommand = decodeRewardCommand(id(8194), { ...bossIntent, items: [{ definition_id: 'Wave3Loot', quantity: 2 }] });
assert.deepEqual(JSON.parse(legacyRewardCommand.values[2]).items, [{ definition_id: 'Wave3Loot', quantity: 2 }]);
assert.throws(() => decodeRewardCommand(id(8194), { ...bossIntent, items: [{ ...bossIntent.items[0], definition_version: 0 }] }), /Invalid reward definition version/);
assert.deepEqual(decodeRewardCommand(id(8195)), rewardCommand);
const committedReward = JSON.parse(await result(rewardCommand.sql, rewardCommand.values));
assert.equal(committedReward.status, 'COMMITTED');
assert.equal(committedReward.mail_ids.length, 2);
assert.equal(await result('SELECT i.definition_version AS result FROM pj_inventory_items i JOIN pj_mail_messages m ON m.attached_item_id = i.item_instance_id WHERE m.mail_id = $1', [committedReward.mail_ids[0]]), 2);
await db.close();
db = new PGlite(testDataPath);
const replayedReward = JSON.parse(await result(rewardCommand.sql, rewardCommand.values));
assert.equal(replayedReward.status, 'REPLAYED');
assert.deepEqual(replayedReward.receipt.mail_ids, committedReward.mail_ids);
const changedReward = decodeRewardCommand(id(8196), { ...bossIntent, gold: '27' });
assert.equal(JSON.parse(await result(changedReward.sql, changedReward.values)).status, 'KEY_REUSED');
// A trusted earned event can arrive after the original character lease ends.
assert.throws(() => sandbox.rpcWorldQuestProgress({ userId: buyer }, null, {}, '{}'), /requires runtime authentication/);
const delayedQuest = { ...questRow, id: 'delayed_earned_progress' };
const earnedEvent = { character_id: buyer, session_epoch: returned.epoch, kind: 'progress',
    earned_at: String(Math.floor(Date.now() / 1000) - 2), // A fully pre-handoff legacy second.
    changes: [{ row: delayedQuest, deltas: [{ id: 'gather', amount: 1 }] }] };
function decodeEarnedCommand(key, intent = earnedEvent) {
    let command;
    sandbox.rpcWorldQuestProgress({}, null, {
        binaryToString: (bytes) => bytes.toString('utf8'),
        base64Decode: (data) => Buffer.from(data, 'base64'),
        sqlQuery: (sql, values) => {
            command = { sql, values: [...values] };
            return [{ result: '{}' }];
        },
    }, JSON.stringify({ idempotency_key: key, schema_version: 1,
        payload_b64: Buffer.from(JSON.stringify(intent), 'utf8').toString('base64') }));
    return command;
}
const earnedKey = id(8200);
const runEarned = async (key, intent = earnedEvent) => {
    const command = decodeEarnedCommand(key, intent);
    return JSON.parse(await result(command.sql, command.values));
};
await exec('UPDATE pj_characters SET session_epoch = session_epoch + 1 WHERE character_id = $1', [buyer]);
const liveEpoch = (BigInt(returned.epoch) + 1n).toString();
const retiredAtUs = async (character, epoch) => BigInt(await result(
    'SELECT (extract(epoch FROM retired_at)*1000000)::bigint::text AS result FROM pj_retired_reward_epochs WHERE character_id=$1 AND session_epoch=$2',
    [character, epoch]));
const questCutoff = await retiredAtUs(buyer, returned.epoch);
for (const [index, stamp] of [questCutoff, questCutoff + 1n, questCutoff / 1000000n].entries()) {
    assert.equal((await runEarned(id(8210 + index), {...earnedEvent, earned_at: String(stamp)})).status, 'STALE');
}
assert.equal((await editQuest(id(8201), earnedEvent)).status, 'CONFLICT');
const committedProgress = await runEarned(earnedKey);
assert.equal(committedProgress.status, 'COMMITTED');
assert.equal(committedProgress.quest_progress_epoch, liveEpoch);
const gatherCount = (reply) => reply.quests.find(row => row.id === delayedQuest.id).objectives.find(goal => goal.id === 'gather').count;
assert.equal(gatherCount(committedProgress), 1);
await db.close();
db = new PGlite(testDataPath);
assert.equal((await runEarned(earnedKey)).status, 'REPLAYED');
assert.equal(gatherCount(await runEarned(earnedKey)), 1);
assert.equal((await runEarned(earnedKey, { ...earnedEvent, session_epoch: liveEpoch })).status, 'KEY_REUSED');
assert.equal((await runEarned(id(8202), { ...earnedEvent, session_epoch: (BigInt(liveEpoch) + 1n).toString() })).status, 'CONFLICT');
assert.equal((await runEarned(id(8203), { ...earnedEvent, earned_at: String(Math.floor(Date.now() / 1000) - 7 * 86400) })).status, 'STALE');
assert.equal((await runEarned(id(8204), { ...earnedEvent,
    changes: [{ row: questRow, deltas: [{ id: 'gather', amount: 1 }] }] })).status, 'COMMITTED');
assert.equal(await result('SELECT state AS result FROM pj_quest_states WHERE character_id = $1 AND quest_id = $2', [buyer, questRow.id]), 'CLAIMED');
assert.equal(gatherCount(await runEarned(id(8205), {...earnedEvent, earned_at: String(questCutoff - 1n)})), 2);

// Run the trusted Nakama command with an authored quest reward, including a
// partial stack merge that must be rolled back when there is no second slot.
const questOwner = id(13000);
const rewardStack = id(13001);
const occupiedSlot = id(13002);
await exec(`INSERT INTO pj_characters(character_id, account_id, char_name, class_id, session_epoch, level, xp, inventory_capacity)
    VALUES ($1, $2, 'QuestOwner', 'Test', 1, 5, 450, 2)`, [questOwner, account]);
await exec(`INSERT INTO pj_inventory_items(item_instance_id, owner_character_id, owner_scope, definition_id,
    definition_version, quantity, enhance_level, slot_index, equipped_slot)
    VALUES ($1,$3,'CHAR_INV','QuestReward',2,4,1,0,NULL), ($2,$3,'CHAR_INV','QuestReward',2,1,1,1,1)`,
    [rewardStack, occupiedSlot, questOwner]);
const travelQuest = { id: 'travel.migration013', count: 0, tracked: true, required: 1, definition_version: 2, objectives: [] };
const questOwnerIntent = { character_id: questOwner, session_epoch: '1' };
assert.equal((await editQuest(id(13003), { ...questOwnerIntent, kind: 'accept', quest: travelQuest.id, row: travelQuest })).status, 'COMMITTED');
assert.equal((await editQuest(id(13004), { ...questOwnerIntent, kind: 'progress',
    changes: [{ row: travelQuest, deltas: [{ id: '', amount: 1 }] }] })).status, 'COMMITTED');
const grantQuest = { ...questOwnerIntent, kind: 'claim', quest: travelQuest.id, definition_version: 2,
    expected_profile_revision: '1', reward_level: 6, reward_xp: '72',
    reward_items: [{ definition: 'QuestReward', version: 2, level: 1, quantity: 3, max_stack: 5 }] };
const questGrantKey = id(13005);
async function runQuestGrant(key, intent = grantQuest) {
    let command;
    sandbox.rpcWorldQuestEdit({}, null, {
        binaryToString: bytes => bytes.toString('utf8'),
        base64Decode: data => Buffer.from(data, 'base64'),
        sqlQuery: (sql, values) => {
            command = { sql, values: [...values] };
            return [{ result: '{}' }];
        },
    }, JSON.stringify({ idempotency_key: key, schema_version: 1,
        payload_b64: Buffer.from(JSON.stringify(intent), 'utf8').toString('base64') }));
    return JSON.parse(await result(command.sql, command.values));
}
const readQuestOwner = () => result('SELECT pj_online_inventory($1,1) AS result', [questOwner]);
const bagFull = await runQuestGrant(questGrantKey);
assert.equal(bagFull.status, 'INVENTORY_FULL');
assert.equal(bagFull.items.find(row => row.id === rewardStack).count, 4);
assert.equal(bagFull.items.find(row => row.id === occupiedSlot).count, 1);
assert.equal(bagFull.level, 5);
assert.equal(bagFull.xp, '450');
assert.equal(bagFull.quests[0].id, travelQuest.id);
assert.equal(await result('SELECT count(*)::int AS result FROM pj_idempotency_receipts WHERE idempotency_key = $1', [questGrantKey]), 0);
assert.equal((await runQuestGrant(questGrantKey, { ...grantQuest, definition_version: 1 })).status, 'STALE');
assert.equal((await runQuestGrant(questGrantKey, { ...grantQuest, expected_profile_revision: '2' })).status, 'STALE');
assert.equal((await runQuestGrant(questGrantKey, { ...grantQuest, session_epoch: '2' })).status, 'CONFLICT');
await exec("UPDATE pj_inventory_items SET owner_scope = 'DESTROYED', equipped_slot = NULL WHERE item_instance_id = $1", [occupiedSlot]);
const paidQuest = await runQuestGrant(questGrantKey);
assert.equal(paidQuest.status, 'COMMITTED');
assert.equal(paidQuest.level, 6);
assert.equal(paidQuest.xp, '72');
assert.equal(paidQuest.profile_revision, '2');
assert.equal(paidQuest.completed_quest_count, 1);
assert.equal(paidQuest.completed_quest, travelQuest.id);
assert.deepEqual(paidQuest.completed_travel_quests, [travelQuest.id]);
assert.deepEqual(paidQuest.quests, []);
assert.deepEqual(paidQuest.items.map(row => [row.count, row.version, row.order]), [[5, 2, 0], [2, 2, 1]]);
assert.equal(paidQuest.items[0].id, rewardStack);
await db.close();
db = new PGlite(testDataPath);
const replayedQuest = await runQuestGrant(questGrantKey);
assert.equal(replayedQuest.status, 'REPLAYED');
assert.equal(replayedQuest.completed_quest, travelQuest.id);
assert.deepEqual(replayedQuest.items, paidQuest.items);
assert.equal((await runQuestGrant(questGrantKey, { ...grantQuest, reward_xp: '73' })).status, 'KEY_REUSED');
assert.equal((await runQuestGrant(id(13006))).completed_quest, travelQuest.id);
assert.equal((await readQuestOwner()).xp, '72');

// Existing completions remain durable and do not consume active capacity.
await exec(`INSERT INTO pj_quest_states(character_id, quest_id, state, progress_json)
    SELECT $1, 'past.' || n, 'CLAIMED', '{}'::jsonb FROM generate_series(1,130) n`, [questOwner]);
// Reapply the backfill without leaving any earlier function definition installed.
for (const name of ['013_online_quest_rewards.sql', '017_online_advancements.sql', '018_reward_epoch_fence.sql']) {
    await db.exec(await readFile(new URL(name, migrations), 'utf8'));
}
const persistedHistory = await readQuestOwner();
assert.equal(persistedHistory.completed_quest_count, 131);
assert.equal(persistedHistory.ids, undefined);
async function questHistory(count, ordinal, epoch = '1') {
    let command;
    sandbox.rpcWorldQuestHistory({}, null, {
        sqlQuery: (sql, values) => {
            command = { sql, values: [...values] };
            return [{ result: '{}' }];
        },
    }, JSON.stringify({ character_id: questOwner, session_epoch: epoch, count, ordinal }));
    return JSON.parse(await result(command.sql, command.values));
}
assert.throws(() => sandbox.rpcWorldQuestHistory({ userId: questOwner }, null, {}, '{}'), /requires runtime authentication/);
assert.deepEqual(await questHistory(1, 0), { count: 131, status: 'STALE' });
assert.equal((await questHistory(131, 0, '2')).status, 'CONFLICT');
assert.equal((await questHistory(131, 5)).status, 'INVALID');
const historyPages = await Promise.all([0, 1, 2, 3, 4].map(ordinal => questHistory(131, ordinal)));
assert.ok(historyPages.every(page => page.status === 'OK' && page.count === 131));
assert.deepEqual(historyPages.map(page => page.ids.length), [32, 32, 32, 32, 3]);
const completedIds = historyPages.flatMap(page => page.ids);
assert.equal(new Set(completedIds).size, 131);
assert.equal(completedIds.at(-1), travelQuest.id);
await exec(`INSERT INTO pj_quest_states(character_id, quest_id, state, progress_json)
    SELECT $1, 'active.' || n, 'ACTIVE', jsonb_build_object('id','active.' || n) FROM generate_series(1,127) n`, [questOwner]);
const acceptQuest = (key, quest) => editQuest(key, { ...questOwnerIntent, kind: 'accept', quest,
    row: { ...travelQuest, id: quest, event: 'RealEvent' } });
assert.equal((await acceptQuest(id(13007), travelQuest.id)).status, 'STALE');
assert.equal((await acceptQuest(id(13008), 'active.128')).status, 'COMMITTED');
assert.equal((await acceptQuest(id(13009), 'active.129')).status, 'INVALID');
assert.equal((await editQuest(id(13010), { ...questOwnerIntent, kind: 'progress',
    changes: [{ row: travelQuest, deltas: [{ id: '', amount: 1 }] }] })).status, 'COMMITTED');
assert.equal(await result("SELECT count(*)::int AS result FROM pj_quest_states WHERE character_id = $1 AND state = 'ACTIVE'", [questOwner]), 128);
console.log('Phase 013 online quest reward, replay, backfill, owner-page, and 128 active-slot checks passed');
// One physical slot, two accounts. Admission, heartbeat and drain may arrive out of order.
{
    const zone = 'ordered_handoff', worker = id(19000);
    const people = [id(19001), id(19002)];
    for (const [i, who] of people.entries()) {
        await exec('INSERT INTO pj_accounts(account_id,external_sub) VALUES ($1,$2)', [who, 'ordered-'+i]);
        await exec("INSERT INTO pj_characters(character_id,account_id,char_name,class_id) VALUES ($1,$1,$2,'Test')", [who, 'Ordered'+i]);
    }
    const lease = {zone, worker, channel: 1, endpoint:'127.0.0.1:7300', capacity:1, draining:false};
    const heartbeat = (seq, population, extra={}) => pingWorld({...lease, population_seq:String(seq), population, ...extra});
    const poll = (i, slot=null) => result('SELECT pj_player_channel_route($1,$2,$3,1,$4,false) AS result',
        ['ordered-'+i, people[i], zone, slot]);
    const redeem = (ticket, seq) => result('SELECT pj_redeem_world_login_with_social($1) AS result',
        [{...lease, ticket, population_seq:String(seq)}]);
    assert.equal((await heartbeat(1,0)).status, 'OK');
    const first = await poll(0);
    const waiting = await poll(1);
    assert.equal(waiting.status,'QUEUED');
    assert.equal((await redeem(first.ticket,3)).status,'OK');
    assert.equal((await redeem(first.ticket,3)).status,'CONFLICT');
    assert.equal((await heartbeat(2,0)).status,'CONFLICT');
    assert.equal((await poll(1,waiting.slot)).slot,waiting.slot);
    assert.equal((await heartbeat(4,1)).status,'OK');
    assert.equal((await poll(1,waiting.slot)).status,'QUEUED');
    assert.equal((await heartbeat(5,0)).status,'OK');
    const next = await poll(1,waiting.slot);
    assert.equal(next.status,'ROUTED');
    assert.equal((await heartbeat(7,1)).status,'OK');
    assert.equal((await redeem(next.ticket,6)).status,'OK');
    assert.equal(await result('SELECT population AS result FROM pj_world_channels WHERE zone_id=$1',[zone]),1);
    assert.equal((await heartbeat(8,0)).status,'OK');
    assert.equal((await heartbeat(6,0,{draining:true})).status,'CONFLICT');
    assert.equal((await poll(0)).status,'QUEUED');
    await exec("UPDATE pj_world_channels SET leased_until=NOW()-interval '1 second' WHERE zone_id=$1",[zone]);
    assert.equal((await heartbeat(1,0,{worker:id(19003)})).status,'OK');
    assert.equal((await poll(0)).status,'ROUTED');
    console.log('Ordered channel reservation, delayed snapshot, drain and worker takeover passed');
}
// Phase 012 shares the real ticket issuer between direct and routed callers.
const routeZone = 'phase_ad_queue';
const otherAccount = id(12000);
await exec("UPDATE pj_accounts SET external_sub = 'phase-ad-owner' WHERE account_id = $1", [account]);
await exec("INSERT INTO pj_accounts(account_id, external_sub) VALUES ($1, 'phase-ad-other')", [otherAccount]);
const createChannel = (channel, population, capacity, draining = false) => result(
    'SELECT pj_world_channel_heartbeat($1) AS result', [{zone: routeZone, channel, worker: id(12000 + channel),
        endpoint: '127.0.0.1:17000', population, capacity, draining}]);
const route = (character, accountId = account) => result(
    'SELECT pj_route_or_enqueue_channel($1,$2,$3,1) AS result', [accountId, character, routeZone]);
assert.equal((await route(buyer, otherAccount)).status, 'CONFLICT');
assert.equal((await createChannel(1, 0, 1)).status, 'OK');
assert.equal((await createChannel(2, 0, 1)).status, 'OK');
const primary = await route(buyer);
assert.equal(primary.status, 'ROUTED');
assert.equal(primary.channel, 1);
assert.ok(primary.ticket);
assert.equal((await result("SELECT pj_issue_world_login('phase-ad-owner', $1, $2, 1) AS result", [seller, routeZone])).status, 'UNAVAILABLE');
const overflow = await route(seller);
assert.equal(overflow.status, 'ROUTED');
assert.equal(overflow.channel, 2);
await exec('DELETE FROM pj_world_login_tickets WHERE zone_id = $1', [routeZone]);
assert.equal((await createChannel(1, 1, 1)).status, 'OK');
assert.equal((await createChannel(2, 0, 1, true)).status, 'OK');
assert.equal((await route(buyer)).position, 1);
assert.equal((await route(seller)).position, 2);
assert.equal((await route(buyer)).position, 1);
assert.equal((await createChannel(1, 0, 1)).status, 'OK');
assert.equal((await route(seller)).status, 'QUEUED');
assert.equal((await route(buyer)).status, 'ROUTED');
await createChannel(2, 0, 1, false); // A delayed pre-drain packet from the same incarnation.
assert.equal(await result('SELECT draining AS result FROM pj_world_channels WHERE zone_id=$1 AND channel_id=2', [routeZone]), true);
await exec("INSERT INTO pj_idempotency_receipts(idempotency_key, operation, status_code, created_at, expires_at) VALUES ($1,'phase_ad_prune',200,NOW()-interval '21 days',NOW()+interval '6 days'),($2,'phase_ad_prune',200,NOW()-interval '21 days',NOW()-interval '1 day')", [id(12003), id(12004)]);
assert.equal((await result('SELECT pj_prune_expired_receipts(7, 100) AS result', [])).status, 'OK');
assert.equal(await result('SELECT count(*)::int AS result FROM pj_idempotency_receipts WHERE idempotency_key = $1', [id(12003)]), 1);
assert.equal(await result('SELECT count(*)::int AS result FROM pj_idempotency_receipts WHERE idempotency_key = $1', [id(12004)]), 0);
for (const rpc of ['rpcWorldChannelRoute', 'rpcSecurityReportViolation', 'rpcMaintenancePruneReceipts']) {
    assert.throws(() => sandbox[rpc]({userId: 'ordinary-player'}, null, {}, '{}'), /requires runtime authentication/);
}
console.log('Phase 012 owner, admission reservation, overflow, FIFO, receipt expiry, and runtime RPC privilege checks passed');
const huntKey = id(18001);
const hunt = {character_id: buyer, session_epoch: liveEpoch, earned_at: String(Date.now() * 1000),
    xp: 25, cap: 3, requirements: ['100','180'], changes: []};
await exec('UPDATE pj_characters SET level=1,xp=90 WHERE character_id=$1', [buyer]);
const huntResult = (key, terms) => result('SELECT pj_online_hunt($1,$2) AS result', [key, terms]);
const huntRow = {...questRow, id: 'hunt_stickman'};
hunt.changes = [{row: huntRow, deltas: [{id: 'gather', amount: 1}]}];
const firstHunt = await huntResult(huntKey, hunt);
assert.deepEqual([firstHunt.status, firstHunt.level, firstHunt.xp], ['COMMITTED', 2, '15']);
const replayHunt = await huntResult(huntKey, hunt);
assert.equal(replayHunt.status, 'REPLAYED');
const huntCount = reply => reply.quests.find(q => q.id === huntRow.id).objectives.find(o => o.id === 'gather').count;
assert.deepEqual([huntCount(firstHunt), huntCount(replayHunt)], [1, 1]);
assert.equal((await huntResult(huntKey, {...hunt, xp: 26})).status, 'KEY_REUSED');
const cappedHunt = await huntResult(id(18002), {...hunt, xp: 1000});
assert.deepEqual([cappedHunt.xp, huntCount(cappedHunt)], ['0', 2]);
assert.equal((await huntResult(id(18003), {...hunt, changes: [{}]})).status, 'CONFLICT');
// A first delivery from a retired epoch must predate its own cutoff, even after
// two handoffs. Replaying an existing receipt must not apply the deltas again.
await exec('UPDATE pj_characters SET session_epoch=session_epoch+1 WHERE character_id=$1', [buyer]);
const huntCutoff = await retiredAtUs(buyer, liveEpoch);
await exec('UPDATE pj_characters SET session_epoch=session_epoch+1 WHERE character_id=$1', [buyer]);
const currentHuntEpoch = (BigInt(liveEpoch) + 2n).toString();
const preHandoff = {...hunt, earned_at: String(huntCutoff - 1n)};
const delayedHunt = await huntResult(id(18004), preHandoff);
assert.deepEqual([delayedHunt.status, delayedHunt.quest_progress_epoch, huntCount(delayedHunt)], ['COMMITTED', currentHuntEpoch, 3]);
for (const [index, stamp] of [huntCutoff, huntCutoff + 1n, huntCutoff / 1000000n].entries()) {
    assert.equal((await huntResult(id(18005 + index), {...hunt, earned_at: String(stamp)})).status, 'STALE');
}
assert.equal((await huntResult(id(18008), {...hunt, changes: [], earned_at: String(huntCutoff)})).status, 'STALE');
assert.equal((await huntResult(id(18009), {...hunt, session_epoch: '1'})).status, 'STALE');
assert.equal((await huntResult(huntKey, hunt)).status, 'REPLAYED');
const retriedHunt = await huntResult(id(18004), preHandoff);
assert.deepEqual([retriedHunt.status, huntCount(retriedHunt)], ['REPLAYED', 3]);
assert.equal(retriedHunt.quest_revision, delayedHunt.quest_revision);
assert.equal((await huntResult(id(18010), {...hunt, session_epoch: currentHuntEpoch,
    earned_at: String(huntCutoff / 1000000n), changes: []})).status, 'COMMITTED');
assert.throws(() => sandbox.rpcWorldHunt({userId: 'ordinary-player'}, null, {}, '{}'), /requires runtime authentication/);
console.log('Hunt XP rollover, replay, mismatched receipt, level cap and invalid quest transaction passed');
// Deliver a mixed six-monster pull out of order and redeliver it after reopening the DB.
// The first character earns all six credits. The second earns only the two submitted assists.
const packQuest = {...questRow, id: 'hunt_pack'};
const packDeltas = [{row: packQuest, deltas: [{id: 'gather', amount: 1}]}];
const packXP = [25, 25, 25, 45, 45, 45];
const packCredits = [];
for (const [who, character] of [buyer, seller].entries()) {
    const epoch = await result('SELECT session_epoch::text AS result FROM pj_characters WHERE character_id=$1', [character]);
    await exec('UPDATE pj_characters SET level=1,xp=90 WHERE character_id=$1', [character]);
    for (const index of (who === 0 ? [4, 0, 5, 1, 3, 2] : [0, 5])) {
        const terms = {...hunt, character_id: character, session_epoch: epoch, cap: 5, xp: packXP[index], changes: packDeltas};
        const key = id(18100 + 10 * who + index);
        assert.equal((await huntResult(key, terms)).status, 'COMMITTED');
        packCredits.push({key, terms});
    }
}
await db.close();
db = new PGlite(testDataPath);
for (const {key, terms} of packCredits.reverse()) {
    const reply = await huntResult(key, terms);
    assert.equal(reply.status, 'REPLAYED');
    const count = reply.quests.find(q => q.id === packQuest.id).objectives.find(o => o.id === 'gather').count;
    assert.deepEqual([reply.level, reply.xp, count], terms.character_id === buyer ? [3, '20', 3] : [2, '60', 2]);
}
console.log('Mixed pull, two reward recipients, objective cap and reversed delivery after DB restart passed');
assert.throws(() => sandbox.rpcWorldCommerce({userId: buyer}, null, {}, '{}'), /requires runtime authentication/);
for (const action of [
    {kind: 'list', item, price: '9007199254740993', duration: 60, expected_inventory_revision: '2'},
    {kind: 'withdraw', guild: id(20010), slot: 7, expected_revision: '9'},
]) {
    const intent = {character_id: seller, session_epoch: '2', ...action};
    const key = id(20011);
    let forwarded;
    sandbox.rpcWorldCommerce({}, null, {
        binaryToString: data => data.toString('utf8'),
        base64Decode: data => Buffer.from(data, 'base64'),
        sqlQuery: (sql, values) => {
            assert.match(sql, /pj_online_commerce/);
            forwarded = [values[0], JSON.parse(values[1])];
            return [{result: '{}'}];
        },
    }, JSON.stringify({idempotency_key: key, schema_version: 1,
        payload_b64: Buffer.from(JSON.stringify(intent)).toString('base64')}));
    assert.deepEqual(forwarded, [key, intent]);
}
await db.exec(`
DO $$
DECLARE
    a UUID := gen_random_uuid();
    seller UUID := gen_random_uuid();
    buyer UUID := gen_random_uuid();
    goods UUID := gen_random_uuid();
    guild UUID := gen_random_uuid();
    bank UUID := gen_random_uuid();
    k UUID := gen_random_uuid();
    worker UUID := gen_random_uuid();
    r JSONB;
    req JSONB;
    listing UUID;
    letter UUID;
    rev BIGINT;
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(a,'commerce-test');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(seller,a,'CommerceSeller','Test',1),(buyer,a,'CommerceBuyer','Test',1);
    PERFORM pj_world_channel_heartbeat(jsonb_build_object('worker',worker,'zone','Commerce','channel',1,
        'population',0,'capacity',1,'endpoint','127.0.0.1:7890','draining',FALSE,'population_seq','1'));
    r := pj_issue_world_login('commerce-test',seller,'Commerce',1);
    r := pj_redeem_world_login_with_social(jsonb_build_object('worker',worker,'zone','Commerce','channel',1,
        'ticket',r->>'ticket','population_seq','2'));
    IF r->'commerce_version' IS DISTINCT FROM '1'::JSONB OR r->>'epoch' IS DISTINCT FROM '2'
        OR NOT r ? 'blocked_characters' THEN RAISE EXCEPTION 'commerce login %',r; END IF;
    INSERT INTO pj_inventory_items(item_instance_id,owner_character_id,owner_scope,definition_id,slot_index)
        VALUES(goods,seller,'CHAR_INV','Test',0),(bank,NULL,'GUILD_BANK','Gem',-1);
    req := jsonb_build_object('kind','list','character_id',seller,'session_epoch','2','item',goods,
        'price','100','duration',60,'expected_inventory_revision','1');
    IF pj_online_commerce(k,req)->>'status' IS DISTINCT FROM 'INSUFFICIENT_FUNDS' THEN RAISE EXCEPTION 'funds'; END IF;
    INSERT INTO pj_currency_balances(owner_id,currency_code,balance) VALUES(seller,'GOLD',10),(buyer,'GOLD',100);
    IF pj_online_commerce(k,req || '{"session_epoch":"1"}')->>'status' IS DISTINCT FROM 'CONFLICT'
        THEN RAISE EXCEPTION 'stale lease'; END IF;
    UPDATE pj_inventory_items SET equipped_slot=1 WHERE item_instance_id=goods;
    IF pj_online_commerce(k,req)->>'status' IS DISTINCT FROM 'STALE' THEN RAISE EXCEPTION 'equipped'; END IF;
    UPDATE pj_inventory_items SET equipped_slot=NULL WHERE item_instance_id=goods;
    r := pj_online_commerce(k,req);
    IF r->>'status' IS DISTINCT FROM 'COMMITTED' OR r->>'inventory_revision' IS DISTINCT FROM '2'
        OR r->'items' IS DISTINCT FROM '[]'::JSONB OR r->>'deposit' IS DISTINCT FROM '5' THEN RAISE EXCEPTION 'list %',r; END IF;
    listing := (r->>'listing_id')::UUID;
    r := pj_market_page(buyer,1,'auction','teST',0,NULL);
    IF NOT EXISTS(SELECT FROM jsonb_array_elements(r->'entries') e WHERE e->>'id'=listing::TEXT AND e->>'price'='100')
        OR EXISTS(SELECT FROM jsonb_array_elements(pj_market_page(buyer,1,'auction','Test',100,listing)->'entries') e
            WHERE e->>'id'=listing::TEXT) OR pj_market_page(buyer,2,'bag','',0,NULL)->>'status'<>'INVALID'
        THEN RAISE EXCEPTION 'market page, cursor or session fence %',r; END IF;
    IF pj_online_commerce(k,req || '{"expected_inventory_revision":"2"}')->>'status' IS DISTINCT FROM 'REPLAYED'
        OR pj_online_commerce(k,req || '{"price":"99"}')->>'status' IS DISTINCT FROM 'KEY_REUSED'
        OR (SELECT sum(delta_amount) FROM pj_ledger_entries JOIN pj_ledger_transactions USING(tx_id)
            WHERE idempotency_key=k) IS DISTINCT FROM 0 THEN RAISE EXCEPTION 'deposit replay'; END IF;
    UPDATE pj_auction_listings SET expires_at=statement_timestamp()-INTERVAL '1 second' WHERE listing_id=listing;
    r := pj_prune_expired_receipts(7,100);
    IF r->>'expired_auctions' IS DISTINCT FROM '1' OR pj_expire_auctions(1) <> 0 THEN RAISE EXCEPTION 'expiry %',r; END IF;
    SELECT mail_id INTO STRICT letter FROM pj_mail_messages WHERE attached_item_id=goods;
    r := pj_claim_mail(gen_random_uuid(),jsonb_build_object('character_id',seller,'session_epoch','2','mail_id',letter));
    IF r->>'status' IS DISTINCT FROM 'COMMITTED' THEN RAISE EXCEPTION 'return %',r; END IF;
    r := pj_online_commerce(gen_random_uuid(),req || '{"expected_inventory_revision":"3"}');
    IF r->>'status' IS DISTINCT FROM 'COMMITTED' OR r->>'listing_id'=listing::TEXT THEN RAISE EXCEPTION 'relist %',r; END IF;
    r := pj_auction_buyout(gen_random_uuid(),jsonb_build_object('buyer_char_id',buyer,'session_epoch','1',
        'expected_revision','1','listing_id',r->>'listing_id'));
    IF r->>'status' IS DISTINCT FROM 'COMMITTED' THEN RAISE EXCEPTION 'buyout %',r; END IF;

    INSERT INTO pj_guilds(guild_id,guild_name,master_char_id) VALUES(guild,'CommerceGuild',buyer);
    INSERT INTO pj_guild_members(guild_id,character_id,rank_tier) VALUES(guild,seller,0);
    INSERT INTO pj_guild_bank_items(guild_id,slot_index,item_instance_id) VALUES(guild,7,bank) RETURNING revision INTO rev;
    req := jsonb_build_object('kind','withdraw','character_id',seller,'session_epoch','2','guild',guild,'slot',7,'expected_revision',rev::TEXT);
    k := gen_random_uuid();
    IF pj_online_commerce(k,req)->>'status' IS DISTINCT FROM 'DENIED' THEN RAISE EXCEPTION 'rank'; END IF;
    UPDATE pj_guild_members SET rank_tier=1,daily_withdraws=3 WHERE guild_id=guild;
    IF pj_market_page(seller,2,'bank','',0,NULL)#>>'{entries,0,id}' IS DISTINCT FROM bank::TEXT
        OR pj_market_page(buyer,1,'bank','',0,NULL)->'entries' IS DISTINCT FROM '[]'::JSONB
        THEN RAISE EXCEPTION 'bank visibility'; END IF;
    IF pj_online_commerce(k,req)->>'status' IS DISTINCT FROM 'DENIED' THEN RAISE EXCEPTION 'daily cap'; END IF;
    UPDATE pj_guild_members SET withdraw_day=withdraw_day-1 WHERE guild_id=guild;
    IF pj_online_commerce(k,req || jsonb_build_object('expected_revision',rev+1))->>'status' IS DISTINCT FROM 'STALE'
        THEN RAISE EXCEPTION 'slot fence'; END IF;
    ALTER TABLE pj_mail_messages ADD CONSTRAINT reject_test_guild_mail CHECK (subject_key <> 'MAIL_GUILD_WITHDRAWAL') NOT VALID;
    BEGIN
        PERFORM pj_online_commerce(k,req);
        RAISE EXCEPTION 'expected mail constraint failure';
    EXCEPTION WHEN check_violation THEN NULL;
    END;
    ALTER TABLE pj_mail_messages DROP CONSTRAINT reject_test_guild_mail;
    IF NOT EXISTS (SELECT 1 FROM pj_guild_bank_items WHERE guild_id=guild AND item_instance_id=bank)
        OR (SELECT daily_withdraws FROM pj_guild_members WHERE guild_id=guild) <> 3
        OR EXISTS (SELECT 1 FROM pj_guild_bank_logs WHERE guild_id=guild)
        THEN RAISE EXCEPTION 'partial withdrawal after mail failure'; END IF;
    r := pj_online_commerce(k,req);
    IF r->>'status' IS DISTINCT FROM 'COMMITTED' OR pj_online_commerce(k,req)->>'status' IS DISTINCT FROM 'REPLAYED'
        OR (SELECT daily_withdraws FROM pj_guild_members WHERE guild_id=guild) <> 1
        OR (SELECT count(*) FROM pj_guild_bank_logs WHERE guild_id=guild) <> 1
        OR (SELECT count(*) FROM pj_mail_messages WHERE attached_item_id=bank) <> 1
        THEN RAISE EXCEPTION 'withdraw %',r; END IF;
    r := pj_claim_mail(gen_random_uuid(),jsonb_build_object('character_id',seller,'session_epoch','2','mail_id',r->>'mail_id'));
    IF r->>'status' IS DISTINCT FROM 'COMMITTED' THEN RAISE EXCEPTION 'guild mail %',r; END IF;
    bank := gen_random_uuid();
    INSERT INTO pj_inventory_items(item_instance_id,owner_scope,definition_id) VALUES(bank,'GUILD_BANK','Gem');
    INSERT INTO pj_guild_bank_items(guild_id,slot_index,item_instance_id) VALUES(guild,7,bank);
    IF pj_online_commerce(gen_random_uuid(),req)->>'status' IS DISTINCT FROM 'STALE'
        THEN RAISE EXCEPTION 'reused slot accepted previous revision'; END IF;
END;
$$;
`);
console.log('Commerce capability, listing deposit, expiry, relisting, purchase and guild bank delivery passed');
await db.exec(`
DO $$
DECLARE
    a UUID := gen_random_uuid(); s UUID := gen_random_uuid(); t UUID := gen_random_uuid();
    one UUID := gen_random_uuid(); two UUID := gen_random_uuid(); g UUID := gen_random_uuid();
    peer UUID := gen_random_uuid(); outsider UUID := gen_random_uuid(); admission UUID;
    w UUID; r JSONB;
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(a,'relay-test');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(s,a,'RelayOne','Test',1),(t,a,'RelayTwo','Test',1),
            (peer,a,'RelayPeer','Test',1),(outsider,a,'RelayOther','Test',1);
    INSERT INTO pj_guilds(guild_id,guild_name,master_char_id) VALUES(g,'RelayGuild',s);
    INSERT INTO pj_guild_members(guild_id,character_id) VALUES(g,s),(g,t),(g,peer);
    FOR n IN 1..2 LOOP
        w := CASE WHEN n=1 THEN one ELSE two END;
        PERFORM pj_world_channel_heartbeat(jsonb_build_object('worker',w,'zone','Relay','channel',n,
            'population',0,'capacity',4,'endpoint','127.0.0.1:787'||n,'draining',FALSE,'population_seq','1'));
        r := pj_issue_world_login('relay-test',CASE WHEN n=1 THEN s ELSE t END,'Relay',n);
        r := pj_redeem_world_login_with_social(jsonb_build_object('worker',w,'zone','Relay','channel',n,
            'ticket',r->>'ticket','population_seq','2'));
        IF n=1 THEN admission := (r->>'guild_membership')::UUID; END IF;
        IF r->>'relay_version' IS DISTINCT FROM '1' OR r->>'guild_relay_version' IS DISTINCT FROM '1'
            OR pj_chat_receive(w)->>'status' IS DISTINCT FROM 'OK'
            THEN RAISE EXCEPTION 'relay login %',r; END IF;
    END LOOP;
    IF pj_chat_send(two,s,2,'world',NULL,'forged')->>'status'<>'DENIED'
        OR pj_chat_send(one,s,1,'world',NULL,'stale')->>'status'<>'DENIED' THEN RAISE EXCEPTION 'sender lease'; END IF;
    PERFORM pj_chat_send(one,s,2,'world',NULL,'public');
    PERFORM pj_chat_send(one,s,2,'whisper',t,'direct');
    r := pj_chat_receive(two);
    IF r#>>'{messages,0,message}' IS DISTINCT FROM 'public' OR r#>>'{messages,1,recipient}' IS DISTINCT FROM t::TEXT
        OR pj_chat_receive(one)->'messages'<>'[]'::JSONB OR pj_chat_receive(two)->'messages'<>'[]'::JSONB
        THEN RAISE EXCEPTION 'relay ordering, self or duplicate %',r; END IF;
    UPDATE pj_characters SET chat_worker=one,chat_epoch=1 WHERE character_id IN(peer,outsider);
    PERFORM pj_chat_send(one,s,2,'guild',g,'guild');
    IF pj_chat_receive(two)#>>'{messages,0,guild}' IS DISTINCT FROM 'true'
        OR pj_chat_receive(one)->'messages'<>'[]'::JSONB THEN RAISE EXCEPTION 'legacy guild duplicated'; END IF;
    IF pj_chat_send(one,outsider,1,'guild_member',admission,'forged')->>'status' IS DISTINCT FROM 'DENIED'
        OR pj_chat_send(one,s,2,'guild_member',g,'wrong id')->>'status' IS DISTINCT FROM 'DENIED'
        OR pj_chat_send(one,s,2,'guild',gen_random_uuid(),'wrong guild')->>'status' IS DISTINCT FROM 'DENIED'
        THEN RAISE EXCEPTION 'guild admission bypass'; END IF;
    r := pj_chat_send(one,s,2,'guild_member',admission,'unified');
    IF r->>'queued' IS DISTINCT FROM '3' THEN RAISE EXCEPTION 'guild fanout %',r; END IF;
    r := pj_chat_receive(one);
    IF jsonb_array_length(r->'messages')<>2 OR NOT (r->'messages' @> jsonb_build_array(
        jsonb_build_object('recipient',s,'guild_membership',admission,'guild',TRUE),
        jsonb_build_object('recipient',peer,'epoch','1','guild',TRUE)))
        THEN RAISE EXCEPTION 'local guild echo or peer %',r; END IF;
    r := pj_chat_receive(two);
    IF jsonb_array_length(r->'messages')<>1 OR r#>>'{messages,0,recipient}' IS DISTINCT FROM t::TEXT
        OR (r->>'min_remaining_ms')::INT NOT BETWEEN 0 AND 5000
        THEN RAISE EXCEPTION 'remote guild %',r; END IF;
    PERFORM pj_chat_send(one,s,2,'guild_member',admission,'before rejoin');
    DELETE FROM pj_guild_members WHERE character_id=t;
    INSERT INTO pj_guild_members(guild_id,character_id) VALUES(g,t);
    IF pj_chat_receive(two)->>'filtered' IS DISTINCT FROM '1' THEN RAISE EXCEPTION 'rejoined recipient'; END IF;
    DELETE FROM pj_guild_members WHERE character_id=s;
    INSERT INTO pj_guild_members(guild_id,character_id) VALUES(g,s);
    IF pj_chat_receive(one)->>'filtered' IS DISTINCT FROM '2'
        OR pj_chat_send(one,s,2,'guild_member',admission,'stale')->>'status' IS DISTINCT FROM 'DENIED'
        THEN RAISE EXCEPTION 'rejoined sender'; END IF;
    SELECT membership_id INTO admission FROM pj_guild_members WHERE character_id=s;
    UPDATE pj_guild_members SET rank_tier=2 WHERE character_id=s;
    IF pj_chat_send(one,s,2,'guild_member',admission,'expiry')->>'queued' IS DISTINCT FROM '3'
        THEN RAISE EXCEPTION 'rank change broke admission'; END IF;
    UPDATE pj_chat_transit SET expires_at=statement_timestamp() WHERE sender=s;
    r := pj_chat_receive(two);
    IF r->>'expired' IS DISTINCT FROM '3' OR r->'messages'<>'[]'::JSONB THEN RAISE EXCEPTION 'expiry %',r; END IF;
    PERFORM pj_chat_send(one,s,2,'guild_member',admission,'mute and travel');
    PERFORM pj_set_chat_block(peer,1,1,s,TRUE);
    UPDATE pj_characters SET chat_worker=one,session_epoch=3,chat_epoch=3 WHERE character_id=t;
    r := pj_chat_receive(one);
    IF r->>'filtered' IS DISTINCT FROM '1' OR r#>>'{messages,0,recipient}' IS DISTINCT FROM s::TEXT
        OR pj_chat_receive(two)->>'filtered' IS DISTINCT FROM '1'
        THEN RAISE EXCEPTION 'guild block or old worker retained delivery %',r; END IF;
    IF pj_chat_send(one,s,2,'guild_member',admission,'after travel')->>'queued' IS DISTINCT FROM '2'
        THEN RAISE EXCEPTION 'blocked guild member was queued'; END IF;
    r := pj_chat_receive(one);
    IF NOT (r->'messages' @> jsonb_build_array(jsonb_build_object('recipient',t,'epoch','3')))
        THEN RAISE EXCEPTION 'new guild destination %',r; END IF;
    UPDATE pj_characters SET chat_worker=two,session_epoch=4,chat_epoch=4 WHERE character_id=t;
    FOR n IN 1..33 LOOP
        PERFORM pj_chat_send(one,s,2,'guild_member',admission,'page '||n);
    END LOOP;
    r := pj_chat_receive(two);
    IF jsonb_array_length(r->'messages')<>32 OR r#>>'{messages,31,message}' IS DISTINCT FROM 'page 32'
        OR pj_chat_receive(two)#>>'{messages,0,message}' IS DISTINCT FROM 'page 33'
        THEN RAISE EXCEPTION 'guild receive bound'; END IF;
    UPDATE pj_guild_members SET joined_at=joined_at+INTERVAL '1 second' WHERE character_id=s;
    r := pj_chat_receive(one);
    IF r->>'filtered' IS DISTINCT FROM '32'
        OR pj_chat_receive(one)->>'filtered' IS DISTINCT FROM '1'
        OR pj_chat_send(one,s,2,'guild_member',admission,'replaced')->>'status' IS DISTINCT FROM 'DENIED'
        THEN RAISE EXCEPTION 'in-place membership replacement retained queued messages'; END IF;
    PERFORM pj_chat_send(one,s,2,'guild',g,'left');
    DELETE FROM pj_guild_members WHERE character_id=t;
    PERFORM pj_chat_send(one,s,2,'whisper',t,'block');
    PERFORM pj_set_chat_block(t,4,1,s,TRUE);
    IF pj_chat_receive(two)->'messages'<>'[]'::JSONB THEN RAISE EXCEPTION 'blocked or revoked'; END IF;
    PERFORM pj_set_chat_block(t,4,2,s,FALSE);
    PERFORM pj_chat_send(one,s,2,'whisper',t,'old');
    UPDATE pj_characters SET session_epoch=5 WHERE character_id=t;
    IF pj_chat_receive(two)->'messages'<>'[]'::JSONB THEN RAISE EXCEPTION 'wrong session'; END IF;
END;
$$;
`);
console.log('Market pages and two-worker relay leases, ordering, block, replay and guild visibility passed');
{
    const chat = { character_id: buyer, session_epoch: '2', worker: id(21000), kind: 'guild_member',
        target: id(21001), message: 'hello' };
    let submitted;
    const nk = { sqlQuery(sql, args) { submitted = { sql, args }; return [{ result: '{"status":"OK"}' }]; } };
    const send = command => sandbox.rpcWorldChatSend({}, null, nk, JSON.stringify(command));
    assert.throws(() => sandbox.rpcWorldChatSend({ userId: buyer }, null, nk, JSON.stringify(chat)), /runtime authentication/);
    assert.throws(() => send({ ...chat, target: 'Guild_1' }), /Invalid identifier/);
    assert.throws(() => send({ ...chat, kind: 'party' }), /Invalid chat/);
    send(chat);
    assert.match(submitted.sql, /pj_chat_send/);
    assert.deepEqual(Array.from(submitted.args), [chat.worker, buyer, '2', 'guild_member', chat.target, 'hello']);
}
assert.throws(() => sandbox.rpcWorldRegionTransfer({userId: buyer}, null, {}, '{}'), /requires runtime authentication/);
{
    const command = { character_id: buyer, session_epoch: '1', worker: id(21000), channel: 11, zone: 'Continent',
        action: 'prepare', position: {x: 0, y: 12.25, z: 182, yaw: 70} };
    const key = id(21001);
    let submitted;
    sandbox.rpcWorldRegionTransfer({}, null, {
        binaryToString: bytes => bytes.toString('utf8'),
        base64Decode: bytes => Buffer.from(bytes, 'base64'),
        sqlQuery: (sql, values) => {
            assert.match(sql, /pj_region_transfer/);
            submitted = [values[0], JSON.parse(values[1])];
            return [{result:'{}'}];
        }
    }, JSON.stringify({ idempotency_key: key, schema_version: 1,
        payload_b64: Buffer.from(JSON.stringify({...command, destination_channel: 777})).toString('base64') }));
    assert.deepEqual(submitted, [key, command]);
    const checkpoint = {...command, action: 'checkpoint', idempotency_key: key};
    assert.throws(() => sandbox.rpcWorldRegionTransfer({}, null, {}, JSON.stringify(checkpoint)), /Invalid revision/);
    sandbox.rpcWorldRegionTransfer({}, null, {
        sqlQuery: (sql, values) => {
            assert.equal(JSON.parse(values[1]).checkpoint_seq, '9007199254740993');
            return [{result:'{}'}];
        }
    }, JSON.stringify({...checkpoint, checkpoint_seq: '9007199254740993'}));
    assert.throws(() => sandbox.rpcWorldRegionTransfer({}, null, {}, JSON.stringify({...command, idempotency_key: key,
        position: {...command.position, yaw: 181}})), /Invalid region position/);
}
await db.exec(`
DO $$
DECLARE
    account UUID := gen_random_uuid();
    actor UUID := gen_random_uuid();
    west UUID := gen_random_uuid();
    east UUID := gen_random_uuid();
    west_lease JSONB;
    east_lease JSONB;
    enter JSONB;
    login JSONB;
    req JSONB;
    r JSONB;
    reservation JSONB;
    k UUID := gen_random_uuid();
    position_value JSONB := '{"x":0,"y":12.25,"z":182,"yaw":70}';
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(account,'regional-player');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id) VALUES(actor,account,'Regional','Test');
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES ('Continent',11,-10000,-5000,0,5000,-200,0,182,TRUE),
               ('Continent',12,0,-5000,10000,5000,200,0,182,FALSE);
    BEGIN
        INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z)
            VALUES ('Continent',13,-50,0,50,50,0,0,100);
        RAISE EXCEPTION 'overlapping region accepted';
    EXCEPTION WHEN check_violation THEN NULL;
    END;
    west_lease := jsonb_build_object('zone','Continent','channel',11,'worker',west,'endpoint','127.0.0.1:8111',
        'population',0,'capacity',8,'draining',FALSE,'population_seq','1','region_version',1);
    east_lease := west_lease || jsonb_build_object('channel',12,'worker',east,'endpoint','127.0.0.1:8112','capacity',1);
    IF pj_region_heartbeat(west_lease-'region_version')->>'status' IS DISTINCT FROM 'CONFLICT'
        OR pj_region_heartbeat(west_lease)#>>'{region,max_x}' IS DISTINCT FROM '0'
        OR pj_region_heartbeat(east_lease)#>>'{region,min_x}' IS DISTINCT FROM '0'
        THEN RAISE EXCEPTION 'region setup'; END IF;
    enter := pj_player_channel_route('regional-player',actor,'Continent',12,NULL,FALSE);
    IF enter->>'channel' IS DISTINCT FROM '11' OR pj_issue_player_exact_login('regional-player',actor,'Continent',12)->>'status'
        IS DISTINCT FROM 'UNAVAILABLE' THEN RAISE EXCEPTION 'wrong entry %',enter; END IF;
    login := pj_redeem_region_login(west_lease || jsonb_build_object('ticket',enter->>'ticket','population_seq','2'));
    IF login#>>'{region_position,x}' IS DISTINCT FROM '-200' OR login->>'epoch' IS DISTINCT FROM '1'
        THEN RAISE EXCEPTION 'entry position %',login; END IF;
    req := west_lease || jsonb_build_object('character_id',actor,'session_epoch','1','action','prepare','position',position_value);
    IF pj_region_transfer(k,req || jsonb_build_object('worker',east))->>'status' IS DISTINCT FROM 'CONFLICT'
        OR pj_region_transfer(k,req || '{"session_epoch":"2"}')->>'status' IS DISTINCT FROM 'CONFLICT'
        OR pj_region_transfer(k,jsonb_set(req,'{position,x}','-1'))->>'status' IS DISTINCT FROM 'OUTSIDE'
        OR pj_region_transfer(k,jsonb_set(req,'{position,x}','5000'))->>'status' IS DISTINCT FROM 'OUTSIDE'
        THEN RAISE EXCEPTION 'wrong authority or geometry'; END IF;
    PERFORM pj_region_heartbeat(east_lease || '{"population_seq":"2","population":1}');
    IF pj_region_transfer(k,req)->>'status' IS DISTINCT FROM 'UNAVAILABLE' THEN RAISE EXCEPTION 'full region'; END IF;
    PERFORM pj_region_heartbeat(east_lease || '{"population_seq":"3"}');
    reservation := pj_region_transfer(k,req);
    IF reservation->>'channel' IS DISTINCT FROM '12' OR pj_region_transfer(k,req) IS DISTINCT FROM reservation
        OR pj_region_owner(actor,'Continent')<>11 THEN RAISE EXCEPTION 'prepare/retry %',reservation; END IF;
    r := pj_region_transfer(gen_random_uuid(),req || jsonb_build_object('action','cancel','transfer_id',k));
    IF r->>'status' IS DISTINCT FROM 'CANCELLED' OR EXISTS (SELECT FROM pj_world_login_tickets WHERE character_id=actor)
        THEN RAISE EXCEPTION 'cancel %',r; END IF;
    reservation := pj_region_transfer(gen_random_uuid(),req);
    UPDATE pj_world_login_tickets SET expires_at=clock_timestamp()-INTERVAL '1 second'
        WHERE ticket=(reservation->>'ticket')::UUID;
    login := east_lease || jsonb_build_object('ticket',reservation->>'ticket','population_seq','4');
    IF pj_redeem_region_login(login)->>'status' IS DISTINCT FROM 'CONFLICT' OR pj_region_owner(actor,'Continent')<>11
        THEN RAISE EXCEPTION 'expired transfer'; END IF;
    reservation := pj_region_transfer(gen_random_uuid(),req);
    login := east_lease || jsonb_build_object('ticket',reservation->>'ticket','population_seq','5');
    -- A replacement can own the source lease without the character having
    -- logged in on that worker yet. An epoch check alone misses this case.
    BEGIN
        UPDATE pj_world_channels SET leased_until=clock_timestamp()-INTERVAL '1 second'
            WHERE zone_id='Continent' AND channel_id=11;
        r := pj_redeem_region_login(login);
        IF r->>'reason' IS DISTINCT FROM 'REGION_SOURCE_INACTIVE' THEN RAISE EXCEPTION 'expired source redeemed: %', r; END IF;
        PERFORM pj_region_heartbeat(west_lease || jsonb_build_object('worker',gen_random_uuid()));
        r := pj_redeem_region_login(login);
        IF r->>'reason' IS DISTINCT FROM 'REGION_SOURCE_INACTIVE'
            OR (SELECT session_epoch FROM pj_characters WHERE character_id=actor)<>1
            OR (SELECT population FROM pj_world_channels WHERE zone_id='Continent' AND channel_id=12)<>0
            OR NOT EXISTS (SELECT FROM pj_world_login_tickets WHERE ticket=(login->>'ticket')::UUID)
            THEN RAISE EXCEPTION 'source worker replacement crossed authority fence %',r; END IF;
        RAISE SQLSTATE 'PJ026';
    EXCEPTION WHEN SQLSTATE 'PJ026' THEN NULL;
    END;
    -- Simulate lease expiry while redemption is waiting on the character.
    -- The function must restore the ticket, occupancy and epoch on failure.
    CREATE FUNCTION pg_temp.expire_lease_during_redemption() RETURNS TRIGGER LANGUAGE plpgsql AS $expiry$
    BEGIN
        UPDATE pj_world_channels SET leased_until=clock_timestamp()-INTERVAL '1 second'
            WHERE zone_id='Continent' AND channel_id=12;
        RETURN NEW;
    END;
    $expiry$;
    CREATE TRIGGER simulate_late_expiry AFTER UPDATE OF session_epoch ON pj_characters
        FOR EACH ROW EXECUTE FUNCTION pg_temp.expire_lease_during_redemption();
    r := pj_redeem_region_login(login);
    DROP TRIGGER simulate_late_expiry ON pj_characters;
    IF r->>'reason' IS DISTINCT FROM 'REGION_LEASE_EXPIRED'
        OR (SELECT session_epoch FROM pj_characters WHERE character_id=actor)<>1
        OR (SELECT population FROM pj_world_channels WHERE zone_id='Continent' AND channel_id=12)<>0
        OR pj_region_owner(actor,'Continent')<>11 THEN RAISE EXCEPTION 'late expiry was not atomic %',r; END IF;
    r := pj_redeem_region_login(login);
    IF r->'region_position' IS DISTINCT FROM position_value OR r->>'epoch' IS DISTINCT FROM '2'
        OR pj_region_owner(actor,'Continent')<>12 THEN RAISE EXCEPTION 'transfer %',r; END IF;
    IF pj_redeem_region_login(login)->>'status' IS DISTINCT FROM 'CONFLICT'
        OR pj_region_transfer(gen_random_uuid(),req)->>'status' IS DISTINCT FROM 'CONFLICT'
        THEN RAISE EXCEPTION 'reused ticket or old source'; END IF;
    req := east_lease || jsonb_build_object('character_id',actor,'session_epoch','2','action','checkpoint','checkpoint_seq','42',
        'position',jsonb_set(position_value,'{x}','600'));
    k := gen_random_uuid();
    r := pj_region_transfer(k,req);
    IF r->>'status' IS DISTINCT FROM 'OK' OR r->>'checkpoint_seq' IS DISTINCT FROM '42' OR r->>'checkpoint_time' IS NULL
        OR pj_region_transfer(k,req) IS DISTINCT FROM r
        OR pj_region_transfer(gen_random_uuid(),req)->>'status' IS DISTINCT FROM 'CONFLICT'
        OR pj_region_transfer(k,jsonb_set(req,'{position,x}','800'))->>'status' IS DISTINCT FROM 'CONFLICT'
        OR pj_region_transfer(gen_random_uuid(),req-'checkpoint_seq')->>'status' IS DISTINCT FROM 'INVALID'
        OR pj_region_transfer(gen_random_uuid(),jsonb_set(req,'{position,x}','300') || '{"checkpoint_seq":"41"}')->>'status' IS DISTINCT FROM 'STALE'
        THEN RAISE EXCEPTION 'checkpoint order and retry %',r; END IF;
    enter := pj_player_channel_route('regional-player',actor,'Continent',11,NULL,FALSE);
    IF enter->>'status' IS DISTINCT FROM 'QUEUED' THEN RAISE EXCEPTION 'overflowed into wrong region %',enter; END IF;
    PERFORM pj_region_heartbeat(east_lease || '{"population_seq":"6"}');
    enter := pj_player_channel_route('regional-player',actor,'Continent',11,(enter->>'slot')::BIGINT,FALSE);
    login := pj_redeem_region_login(east_lease || jsonb_build_object('ticket',enter->>'ticket','population_seq','7'));
    IF enter->>'channel' IS DISTINCT FROM '12' OR login#>>'{region_position,x}' IS DISTINCT FROM '600'
        THEN RAISE EXCEPTION 'reconnect % %',enter,login; END IF;
    IF pj_region_transfer(gen_random_uuid(),req || '{"checkpoint_seq":"43"}')->>'status' IS DISTINCT FROM 'CONFLICT'
        OR pj_region_transfer(gen_random_uuid(),req || '{"session_epoch":"3","checkpoint_seq":"1"}')->>'status' IS DISTINCT FROM 'OK'
        THEN RAISE EXCEPTION 'checkpoint epoch reset'; END IF;
    req := east_lease || jsonb_build_object('character_id',actor,'session_epoch','3','action','prepare',
        'position',jsonb_set(position_value,'{x}','-100'));
    k := gen_random_uuid();
    reservation := pj_region_transfer(k,req);
    IF reservation->>'channel' IS DISTINCT FROM '11' THEN RAISE EXCEPTION 'reverse route %',reservation; END IF;
    UPDATE pj_characters SET session_epoch=session_epoch+1 WHERE character_id=actor;
    r := pj_redeem_region_login(west_lease || jsonb_build_object('ticket',reservation->>'ticket','population_seq','8'));
    IF r->>'reason' IS DISTINCT FROM 'REGION_SESSION_REPLACED' OR pj_region_owner(actor,'Continent')<>12
        OR (SELECT session_epoch FROM pj_characters WHERE character_id=actor)<>4
        OR (SELECT population FROM pj_world_channels WHERE zone_id='Continent' AND channel_id=11)<>1
        THEN RAISE EXCEPTION 'replaced source did not roll back %',r; END IF;
    PERFORM pj_region_transfer(gen_random_uuid(),req || jsonb_build_object('action','cancel','transfer_id',k));
    enter := pj_player_channel_route('regional-player',actor,'Continent',11,NULL,FALSE);
    PERFORM pj_region_heartbeat(east_lease || '{"population_seq":"9"}');
    enter := pj_player_channel_route('regional-player',actor,'Continent',11,(enter->>'slot')::BIGINT,FALSE);
    login := pj_redeem_region_login(east_lease || jsonb_build_object('ticket',enter->>'ticket','population_seq','10'));
    PERFORM pj_region_heartbeat(east_lease || '{"population_seq":"11","draining":true}');
    req := east_lease || jsonb_build_object('character_id',actor,'session_epoch',login->>'epoch','action','checkpoint',
        'checkpoint_seq','1','position',jsonb_set(position_value,'{x}','750'));
    IF pj_region_transfer(gen_random_uuid(),req)->>'status' IS DISTINCT FROM 'OK'
        THEN RAISE EXCEPTION 'draining worker cannot finish location write'; END IF;
    UPDATE pj_world_channels SET leased_until=clock_timestamp()-INTERVAL '1 second' WHERE zone_id='Continent' AND channel_id=12;
    IF pj_region_transfer(gen_random_uuid(),req || '{"checkpoint_seq":"2"}')->>'status' IS DISTINCT FROM 'CONFLICT'
        THEN RAISE EXCEPTION 'expired worker wrote checkpoint'; END IF;

    -- Offline repartition keeps the committed position, even when the new
    -- rectangle is owned by a different channel. No endpoint is live.
    IF pj_repartition_region_pair('Continent',11,12,'x',100,1)->>'reason' IS DISTINCT FROM 'ACTIVE_WORKER'
        THEN RAISE EXCEPTION 'repartition ignored west lease'; END IF;
    UPDATE pj_world_channels SET leased_until=clock_timestamp()-INTERVAL '1 second' WHERE zone_id='Continent';
    UPDATE pj_world_regions SET spawn_y=100 WHERE zone_id='Continent' AND channel_id=11;
    UPDATE pj_world_regions SET spawn_y=-100,spawn_x=1000 WHERE zone_id='Continent' AND channel_id=12;
    IF pj_repartition_region_pair('Continent',11,12,'x',1001,1)->>'reason' IS DISTINCT FROM 'SPAWN_OWNERSHIP'
        OR pj_repartition_region_pair('Continent',11,12,'x',0,1)->>'status' IS DISTINCT FROM 'UNCHANGED'
        OR pj_repartition_region_pair('Continent',11,12,'y',0,0)->>'reason' IS DISTINCT FROM 'MOVE_LIMIT'
        OR pj_repartition_region_pair('Continent',11,12,'x',750,0)#>>'{review,moves}' IS DISTINCT FROM '0'
        OR pj_repartition_region_pair('Continent',11,12,'x',751,1)#>>'{review,moves}' IS DISTINCT FROM '1'
        THEN RAISE EXCEPTION 'wrong spawn, half-open edge or move limit'; END IF;
    reservation := pj_repartition_region_pair('Continent',11,12,'y',0,1);
    IF reservation->>'status' IS DISTINCT FROM 'PREVIEW' OR reservation#>>'{review,moves}' IS DISTINCT FROM '1'
        OR pj_region_owner(actor,'Continent')<>12 OR (SELECT worker FROM pj_region_sessions WHERE character_id=actor) IS DISTINCT FROM east
        THEN RAISE EXCEPTION 'preview mutated recovery state %',reservation; END IF;
    BEGIN
        PERFORM pj_region_heartbeat(west_lease || jsonb_build_object('worker',gen_random_uuid()));
        UPDATE pj_world_channels SET leased_until=clock_timestamp()-INTERVAL '1 second'
            WHERE zone_id='Continent' AND channel_id=11;
        IF pj_repartition_region_pair('Continent',11,12,'y',0,1,reservation->'review')->>'status' IS DISTINCT FROM 'STALE'
            THEN RAISE EXCEPTION 'review accepted after an intervening worker lifetime'; END IF;
        RAISE SQLSTATE 'PJ026';
    EXCEPTION WHEN SQLSTATE 'PJ026' THEN NULL;
    END;
    INSERT INTO pj_world_login_queue(account_id,character_id,zone_id,region_channel)
        VALUES(account,actor,'Continent',12);
    IF pj_repartition_region_pair('Continent',11,12,'y',0,1,reservation->'review')->>'reason' IS DISTINCT FROM 'LIVE_ADMISSION'
        THEN RAISE EXCEPTION 'queue bypass'; END IF;
    DELETE FROM pj_world_login_queue WHERE character_id=actor AND zone_id='Continent';
    INSERT INTO pj_world_login_tickets(character_id,zone_id,channel_id,incarnation,expires_at)
        VALUES(actor,'Continent',12,east,clock_timestamp()+INTERVAL '30 seconds');
    IF pj_repartition_region_pair('Continent',11,12,'y',0,1,reservation->'review')->>'reason' IS DISTINCT FROM 'LIVE_ADMISSION'
        THEN RAISE EXCEPTION 'ticket bypass'; END IF;
    DELETE FROM pj_world_login_tickets WHERE character_id=actor AND zone_id='Continent';
    BEGIN
        k := gen_random_uuid();
        INSERT INTO pj_dungeon_instances(instance_id,dungeon_id,server_endpoint,expires_at)
            VALUES(k,'AuditMap','127.0.0.1:8100',clock_timestamp()+INTERVAL '1 minute');
        INSERT INTO pj_dungeon_members(instance_id,character_id,return_anchor)
            VALUES(k,actor,'{"zone_id":"Continent","channel_id":12}');
        IF pj_repartition_region_pair('Continent',11,12,'y',0,1,reservation->'review')->>'reason' IS DISTINCT FROM 'DUNGEON_RETURN'
            THEN RAISE EXCEPTION 'pending dungeon return orphaned'; END IF;
        RAISE SQLSTATE 'PJ026';
    EXCEPTION WHEN SQLSTATE 'PJ026' THEN NULL;
    END;
    IF pj_repartition_region_pair('Continent',11,12,'y',1,1,reservation->'review')->>'status' IS DISTINCT FROM 'STALE'
        OR pj_region_owner(actor,'Continent')<>12 THEN RAISE EXCEPTION 'stale boundary changed owner'; END IF;
    r := pj_repartition_region_pair('Continent',11,12,'y',0,1,reservation->'review');
    IF r->>'status' IS DISTINCT FROM 'APPLIED' OR pj_region_owner(actor,'Continent')<>11
        OR NOT EXISTS (SELECT FROM pj_region_sessions WHERE character_id=actor AND worker IS NULL
            AND position=req->'position' AND checkpoint_at IS NOT NULL AND session_epoch=(login->>'epoch')::BIGINT)
        THEN RAISE EXCEPTION 'rotated recovery mismatch %',r; END IF;
    -- A rollback is another reviewed change. Returning to the same original
    -- geometry must not make the old review current again.
    r := pj_repartition_region_pair('Continent',12,11,'x',0,1);
    r := pj_repartition_region_pair('Continent',12,11,'x',0,1,r->'review');
    IF r->>'status' IS DISTINCT FROM 'APPLIED' OR pj_region_owner(actor,'Continent')<>12
        OR pj_repartition_region_pair('Continent',11,12,'y',0,1,reservation->'review')->>'status' IS DISTINCT FROM 'STALE'
        THEN RAISE EXCEPTION 'stale review replayed after rollback %',r; END IF;
    r := pj_repartition_region_pair('Continent',11,12,'x',751,1);
    r := pj_repartition_region_pair('Continent',11,12,'x',751,1,r->'review');
    IF r->>'status' IS DISTINCT FROM 'APPLIED' OR pj_region_owner(actor,'Continent')<>11
        THEN RAISE EXCEPTION 'parallel edge shift %',r; END IF;
    IF pj_region_heartbeat(west_lease || '{"population_seq":"100"}')->>'reason' IS DISTINCT FROM 'REGION_LAYOUT_RETIRED'
        OR pj_region_heartbeat(east_lease || '{"population_seq":"100"}')->>'reason' IS DISTINCT FROM 'REGION_LAYOUT_RETIRED'
        THEN RAISE EXCEPTION 'late worker reactivated after layout change'; END IF;
    west := gen_random_uuid();
    west_lease := west_lease || jsonb_build_object('worker',west,'population_seq','100');
    IF pj_region_heartbeat(west_lease)#>>'{region,max_x}' IS DISTINCT FROM '751'
        THEN RAISE EXCEPTION 'replacement worker did not receive new bounds'; END IF;
    IF pj_region_transfer(gen_random_uuid(),req || jsonb_build_object('channel',11,'worker',west,'checkpoint_seq','2'))->>'status'
        IS DISTINCT FROM 'CONFLICT' THEN RAISE EXCEPTION 'offline record authorized a write'; END IF;
    enter := pj_player_channel_route('regional-player',actor,'Continent',12,NULL,FALSE);
    r := pj_redeem_region_login(west_lease || jsonb_build_object('ticket',enter->>'ticket','population_seq','101'));
    IF enter->>'channel' IS DISTINCT FROM '11' OR r->'region_position' IS DISTINCT FROM req->'position'
        OR (r->>'epoch')::BIGINT IS DISTINCT FROM (login->>'epoch')::BIGINT+1
        OR NOT EXISTS (SELECT FROM pj_region_sessions WHERE character_id=actor AND worker=west AND checkpoint_seq=0)
        THEN RAISE EXCEPTION 'repartition reconnect lost checkpoint % %',enter,r; END IF;
END;
$$;
`);
console.log('Region admission, transfer, cancellation, expiry, queue and reconnect passed');
console.log('Region source lease fence, drained X/Y repartition, stale review, reversal and exact recovery passed');
{
    const beat = {zone:'LiveEdge',channel:1,worker:id(30020),is_dungeon:false,draining:false,endpoint:'127.0.0.1:8211',
        population:1,capacity:4,population_seq:'10',region_version:1,live_cut_version:1,live_cut_id:id(30023),live_cut_ack:'READY'};
    sandbox.rpcWorldChannelHeartbeat({}, null, {sqlQuery(sql, params) {
        assert.match(sql, /pj_region_heartbeat/);
        assert.deepEqual(JSON.parse(params[0]),beat);
        return [{result:'{}'}];
    }}, JSON.stringify({...beat, min_x:-9000, receiver:5}));
    assert.throws(() => sandbox.rpcWorldChannelHeartbeat({},null,{},JSON.stringify({...beat,live_cut_ack:'APPLY'})),
        /Invalid region acknowledgement/);
    const {live_cut_id,live_cut_ack,...base} = beat;
    const probe = {...base,probe_id:live_cut_id,probe_samples:'9007199254740993',probe_p95_us:27000,probe_clear:false};
    const departure = {id:buyer,epoch:'9007199254740993',position:{x:-50,y:0,z:95,yaw:0}};
    const occupied = {...beat,occupied_version:1,layout_generation:'0',released_recoveries:1,departures:[departure]};
    for (const bad of [{...occupied,departures:Array(17).fill(departure)}, {...occupied,live_cut_ack:'REJECT'},
                       {...occupied,departures:[{...departure,position:{...departure.position,yaw:181}}]}]) {
        assert.throws(() => sandbox.rpcWorldChannelHeartbeat({},null,{},JSON.stringify(bad)), /Invalid/);
    }
    for (const body of [probe,{...beat,released_recoveries:64},occupied]) {
        sandbox.rpcWorldChannelHeartbeat({},null,{sqlQuery(sql, params) {
            assert.match(sql, /pj_region_heartbeat/);
            assert.deepEqual(JSON.parse(params[0]),body);
            return [{result:'{}'}];
        }},JSON.stringify({...body,recovery_plan:[buyer],pressure:{streak:3}}));
    }
    assert.throws(() => sandbox.rpcWorldChannelHeartbeat({},null,{},JSON.stringify({...probe,probe_clear:'true'})),
        /Invalid region pressure sample/);
    assert.throws(() => sandbox.rpcWorldChannelHeartbeat({},null,{},JSON.stringify({...probe,live_cut_id,live_cut_ack})),
        /Invalid region pressure sample/);
    assert.throws(() => sandbox.rpcWorldChannelHeartbeat({},null,{},JSON.stringify({...beat,released_recoveries:65})),
        /Invalid recovery acknowledgement/);
}
// LIVE_EDGE_TEST
await db.exec(`
DO $$
DECLARE
    account UUID := gen_random_uuid();
    a UUID := gen_random_uuid();
    b UUID := gen_random_uuid();
    west JSONB := jsonb_build_object('zone','LiveEdge','worker',gen_random_uuid(),'channel',1,'endpoint','127.0.0.1:8211',
        'capacity',4,'population',1,'population_seq','1','draining',false,'region_version',1,'live_cut_version',1);
    east JSONB := west || jsonb_build_object('worker',gen_random_uuid(),'channel',2,'endpoint','127.0.0.1:8212');
    r JSONB;
    ack JSONB;
    prior UUID;
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(account,'live-edge');
    INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
        VALUES(a,account,'LiveWest','Test',7),(b,account,'LiveEast','Test',8);
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES('LiveEdge',1,-2000,-500,0,500,-1000,0,100,true),('LiveEdge',2,0,-500,2000,500,1000,0,100,false);
    PERFORM pj_region_heartbeat(west);
    PERFORM pj_region_heartbeat(east);
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(a,'LiveEdge',1,(west->>'worker')::UUID,7,'{"x":-800,"y":10,"z":100,"yaw":0}'),
              (b,'LiveEdge',2,(east->>'worker')::UUID,8,'{"x":800,"y":10,"z":100,"yaw":0}');
    BEGIN
        UPDATE pj_world_regions SET max_x=-1 WHERE zone_id='LiveEdge' AND channel_id=1;
        RAISE EXCEPTION 'direct active edit accepted';
    EXCEPTION WHEN raise_exception THEN
        IF SQLERRM NOT LIKE 'Stop all workers%' THEN RAISE; END IF;
    END;
    IF pj_begin_live_region_cut('LiveEdge',1,2,'x',-800,0,0)->>'reason' IS DISTINCT FROM 'RECOVERY_IN_STRIP'
        OR pj_begin_live_region_cut('LiveEdge',1,2,'x',-1000,0,0)->>'status' IS DISTINCT FROM 'INVALID'
        OR pj_begin_live_region_cut('LiveEdge',1,2,'y',-100,0,0)->>'status' IS DISTINCT FROM 'INVALID'
        THEN RAISE EXCEPTION 'unsafe live edge'; END IF;
    r := pj_begin_live_region_cut('LiveEdge',1,2,'x',-250,0,0);
    prior := (r->>'cut_id')::UUID;
    IF r->>'status' IS DISTINCT FROM 'PENDING'
        OR pj_begin_live_region_cut('LiveEdge',1,2,'x',-250,0,0)->>'reason' IS DISTINCT FROM 'PENDING'
        OR pj_cancel_live_region_cut('LiveEdge',gen_random_uuid())->>'status' IS DISTINCT FROM 'STALE'
        THEN RAISE EXCEPTION 'concurrent live edits %',r; END IF;
    r := pj_region_heartbeat(west || '{"population_seq":"2"}');
    IF r#>>'{live_cut,max_x}' IS DISTINCT FROM '-250' OR r#>>'{region,max_x}' IS DISTINCT FROM '0'
        THEN RAISE EXCEPTION 'premature ownership %',r; END IF;
    ack := jsonb_build_object('live_cut_id',prior,'live_cut_ack','READY');
    PERFORM pj_region_heartbeat(west || ack || '{"population_seq":"3"}');
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=prior AND donor_ready AND NOT receiver_ready)
        THEN RAISE EXCEPTION 'single acknowledgement'; END IF;
    IF pj_cancel_live_region_cut('LiveEdge',prior)->>'status' IS DISTINCT FROM 'CANCELLED'
        THEN RAISE EXCEPTION 'cancel failed'; END IF;
    r := pj_begin_live_region_cut('LiveEdge',1,2,'x',-250,0,0);
    PERFORM pj_region_heartbeat(east || ack || '{"population_seq":"2"}');
    IF EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id='LiveEdge' AND receiver_ready)
        THEN RAISE EXCEPTION 'old ACK applied to new cut'; END IF;
    ack := jsonb_build_object('live_cut_id',r->>'cut_id','live_cut_ack','READY');
    PERFORM pj_region_heartbeat(east || ack || '{"population_seq":"3"}');
    r := pj_region_heartbeat(west || ack || '{"population_seq":"3"}');
    IF r->>'status' IS DISTINCT FROM 'CONFLICT' THEN RAISE EXCEPTION 'stale heartbeat counted'; END IF;
    -- Fail after the donor shrink but before publishing the receiver edge.
    -- The same heartbeat sequence must be safe to retry after rollback.
    CREATE FUNCTION pg_temp.interrupt_receiver() RETURNS TRIGGER LANGUAGE plpgsql AS $fault$
    BEGIN
        IF NEW.zone_id='LiveEdge' AND NEW.channel_id=2 THEN RAISE SQLSTATE 'PJ028'; END IF;
        RETURN NEW;
    END;
    $fault$;
    CREATE TRIGGER interrupt_receiver BEFORE UPDATE ON pj_world_regions
        FOR EACH ROW EXECUTE FUNCTION pg_temp.interrupt_receiver();
    BEGIN
        PERFORM pj_region_heartbeat(west || ack || '{"population_seq":"4"}');
        RAISE EXCEPTION 'receiver fault not reached';
    EXCEPTION WHEN SQLSTATE 'PJ028' THEN NULL;
    END;
    DROP TRIGGER interrupt_receiver ON pj_world_regions;
    IF NOT EXISTS (SELECT FROM pj_world_regions WHERE zone_id='LiveEdge' AND channel_id=1 AND max_x=0 AND layout_generation=0)
        OR NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id='LiveEdge' AND state='PENDING' AND NOT donor_ready)
        THEN RAISE EXCEPTION 'interrupted shift left partial state'; END IF;
    r := pj_region_heartbeat(west || ack || '{"population_seq":"4"}');
    IF r#>>'{region,max_x}' IS DISTINCT FROM '-250' OR r ? 'live_cut' OR
        NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id='LiveEdge' AND state='APPLIED')
        OR (SELECT count(*) FROM pj_world_regions WHERE zone_id='LiveEdge' AND layout_generation=1)<>2
        OR (SELECT count(*) FROM pj_region_sessions WHERE zone_id='LiveEdge' AND
            ((character_id=a AND channel_id=1 AND worker=(west->>'worker')::UUID AND session_epoch=7)
             OR (character_id=b AND channel_id=2 AND worker=(east->>'worker')::UUID AND session_epoch=8)))<>2
        THEN RAISE EXCEPTION 'live commit disturbed ownership %',r; END IF;
    r := pj_region_heartbeat(east || '{"population_seq":"4"}');
    IF r#>>'{region,min_x}' IS DISTINCT FROM '-250' OR
        pj_begin_live_region_cut('LiveEdge',2,1,'x',0,0,0)->>'status' IS DISTINCT FROM 'STALE'
        THEN RAISE EXCEPTION 'receiver did not converge %',r; END IF;
    IF pj_begin_live_region_cut('LiveEdge',2,1,'x',0,1,1)->>'reason' IS DISTINCT FROM 'LEASE_COOLDOWN'
        THEN RAISE EXCEPTION 'second shift while prior bounds may be in transit'; END IF;
    UPDATE pj_region_live_cuts SET expires_at=clock_timestamp()-INTERVAL '1 second' WHERE zone_id='LiveEdge';
    r := pj_begin_live_region_cut('LiveEdge',2,1,'x',0,1,1);
    ack := jsonb_build_object('live_cut_id',r->>'cut_id','live_cut_ack','REJECT');
    PERFORM pj_region_heartbeat(east || ack || '{"population_seq":"5"}');
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id='LiveEdge' AND state='REJECTED')
        THEN RAISE EXCEPTION 'occupied local strip ignored'; END IF;
    r := pj_begin_live_region_cut('LiveEdge',2,1,'x',0,1,1);
    UPDATE pj_region_live_cuts SET expires_at=clock_timestamp()-INTERVAL '1 second' WHERE zone_id='LiveEdge';
    PERFORM pj_region_heartbeat(west || '{"population_seq":"5"}');
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id='LiveEdge' AND state='EXPIRED')
        THEN RAISE EXCEPTION 'missing worker timeout'; END IF;
    r := pj_begin_live_region_cut('LiveEdge',2,1,'x',0,1,1);
    ack := jsonb_build_object('live_cut_id',r->>'cut_id','live_cut_ack','READY');
    PERFORM pj_region_heartbeat(east || ack || '{"population_seq":"6"}');
    r := pj_region_transfer(gen_random_uuid(),east || jsonb_build_object('character_id',b,'session_epoch','8',
        'action','checkpoint','checkpoint_seq','1','position','{"x":-100,"y":10,"z":100,"yaw":0}'::JSONB));
    IF r->>'status' IS DISTINCT FROM 'OK' THEN RAISE EXCEPTION 'concurrent checkpoint %',r; END IF;
    PERFORM pj_region_heartbeat(west || ack || '{"population_seq":"6"}');
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id='LiveEdge' AND reason='RECOVERY_IN_STRIP')
        OR (SELECT min_x FROM pj_world_regions WHERE zone_id='LiveEdge' AND channel_id=2)<>-250
        THEN RAISE EXCEPTION 'checkpoint race'; END IF;
    r := pj_begin_live_region_cut('LiveEdge',1,2,'x',-300,1,1);
    PERFORM pj_region_heartbeat((east-'live_cut_version') || '{"population_seq":"7"}');
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE cut_id=(r->>'cut_id')::UUID AND reason='UNSUPPORTED')
        THEN RAISE EXCEPTION 'legacy worker allowed to participate'; END IF;
    r := pj_begin_live_region_cut('LiveEdge',1,2,'x',-300,1,1);
    ack := jsonb_build_object('live_cut_id',r->>'cut_id','live_cut_ack','READY');
    PERFORM pj_region_heartbeat(west || ack || '{"population_seq":"7"}');
    UPDATE pj_world_channels SET leased_until=clock_timestamp()-INTERVAL '1 second' WHERE zone_id='LiveEdge' AND channel_id=1;
    PERFORM pj_region_heartbeat(east || ack || '{"population_seq":"8"}');
    IF NOT EXISTS (SELECT FROM pj_region_live_cuts WHERE zone_id='LiveEdge' AND reason='LEASE_EXPIRED')
        OR (SELECT max_x FROM pj_world_regions WHERE zone_id='LiveEdge' AND channel_id=1)<>-250
        THEN RAISE EXCEPTION 'expired donor transferred ownership'; END IF;

    -- Reverse orientation on Y, with a checkpoint exactly on the new edge.
    INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
        VALUES('LiveY',1,-500,0,500,2000,0,1000,100,true),('LiveY',2,-500,-2000,500,0,0,-1000,100,false);
    west := west || jsonb_build_object('zone','LiveY','worker',gen_random_uuid());
    east := east || jsonb_build_object('zone','LiveY','worker',gen_random_uuid());
    PERFORM pj_region_heartbeat(west);
    PERFORM pj_region_heartbeat(east);
    INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
        VALUES(a,'LiveY',1,(west->>'worker')::UUID,7,'{"x":10,"y":250,"z":100,"yaw":0}');
    r := pj_begin_live_region_cut('LiveY',1,2,'y',250,0,0);
    ack := jsonb_build_object('live_cut_id',r->>'cut_id','live_cut_ack','READY');
    PERFORM pj_region_heartbeat(west || ack || '{"population_seq":"2"}');
    r := pj_region_heartbeat(east || ack || '{"population_seq":"2"}');
    IF r#>>'{region,max_y}' IS DISTINCT FROM '250' OR pj_region_owner(a,'LiveY')<>1
        THEN RAISE EXCEPTION 'reverse Y cut %',r; END IF;
END;
$$;
`);
console.log('Live region cut with two occupied leases, cancellation, stale ACK, generation, timeout and checkpoint race passed');
await db.exec(await readFile(new URL('./check-live-region-recovery.sql', import.meta.url), 'utf8'));
console.log('Observed live edge, ordinary occupied handoff, offline recovery release and exact reconnect passed');
await db.exec(await readFile(new URL('./check-occupied-region-cut.sql', import.meta.url), 'utf8'));
await db.exec(await readFile(new URL('./check-occupied-pressure.sql', import.meta.url), 'utf8'));
console.log('Occupied cut, atomic reservations, generation fence, lost reply and receiver replacement passed');
await db.exec(await readFile(new URL('./check-region-approach.sql', import.meta.url), 'utf8'));
console.log('Directed walking corridor, single authority, both ACKs and stale generations passed');
{
    const registrations = env => {
        const ids = new Set();
        sandbox.InitModule({env}, {info() {}}, {}, {registerRpc: name => ids.add(name)});
        return ids;
    };
    assert.equal(registrations({}).has('j_world_party'), true);
    assert.equal(registrations({PROJECT_J_PARTY_API: '1'}).has('j_world_party'), true);
    const cmd = {action:'accept', worker:id(22301), character_id:buyer, session_epoch:'3',
        group_id:id(22302), expected_revision:'9007199254740994', invite_id:id(22303)};
    let submitted;
    const nk = {binaryToString: bytes => bytes.toString('utf8'), base64Decode: x => Buffer.from(x,'base64'),
        sqlQuery(sql, args) {
            assert.match(sql, /pj_party_command/);
            submitted = [args[0], JSON.parse(args[1])];
            return [{result:'{}'}];
        }};
    const send = (ctx, intent) => sandbox.rpcWorldParty(ctx, null, nk, JSON.stringify({
        schema_version:1, idempotency_key:id(22300), payload_b64:Buffer.from(JSON.stringify(intent)).toString('base64')}));
    assert.throws(() => send({userId:buyer},cmd), /runtime authentication/);
    const enabled = {env:{PROJECT_J_PARTY_API:'1'}};
    assert.equal(JSON.parse(send({},cmd)).status, 'DISABLED');
    assert.equal(JSON.parse(send({env:{PROJECT_J_PARTY_API:'0'}},cmd)).status, 'DISABLED');
    assert.equal(submitted, undefined);
    assert.throws(() => send({...enabled,userId:buyer},cmd), /runtime authentication/);
    assert.throws(() => send(enabled, {...cmd,group_id:'Party_1'}), /Invalid identifier/);
    assert.throws(() => send(enabled, {...cmd,expected_revision:0}), /Invalid revision/);
    send(enabled, {...cmd,members:[seller],leader_character_id:buyer});
    assert.deepEqual(submitted, [id(22300),cmd]);
    const calls = [];
    nk.sqlQuery = (sql, args) => { calls.push({sql, args}); return [{result:'{}'}]; };
    send(enabled, {...cmd,party_version:1});
    assert.match(calls.at(-1).sql, /pj_party_command_v1/);
    sandbox.rpcWorldChatSend(enabled,null,nk,JSON.stringify({...cmd,kind:'party',party_version:1,target:cmd.group_id,message:'one'}));
    assert.match(calls.at(-1).sql, /pj_party_chat_send/);
    assert.equal(calls.at(-1).args[4], cmd.expected_revision);
    sandbox.rpcWorldChatReceive(enabled,null,nk,JSON.stringify({worker:cmd.worker,party_version:1}));
    assert.match(calls.at(-1).sql, /pj_chat_receive.*TRUE/);
    const dungeon = { ...cmd, party_version:1, instance_id:id(22401), dungeon_id:'PartyTest',
        lifetime_seconds:60,requester_char_id:buyer,members:{[buyer]:{session_epoch:'3'}} };
    assert.equal(JSON.parse(sandbox.rpcDungeonAllocate({},null,nk,JSON.stringify(dungeon))).status, 'DISABLED');
    sandbox.rpcDungeonAllocate(enabled,null,nk,JSON.stringify(dungeon));
    assert.match(calls.at(-1).sql, /pj_party_dungeon_allocate/);
    assert.equal(JSON.parse(calls.at(-1).args[1]).expected_revision, cmd.expected_revision);
}
await db.exec(`
DO $$
DECLARE
    acct UUID := gen_random_uuid(); ids UUID[]; leases JSONB[]; w UUID;
    workers UUID[] := ARRAY[gen_random_uuid(),gen_random_uuid()];
    key1 UUID := gen_random_uuid(); key2 UUID := gen_random_uuid();
    req JSONB; r JSONB; g JSONB; alt JSONB; invite2 JSONB; invite3 JSONB; old_lease JSONB;
    reservation JSONB; anchor JSONB; roster UUID; instance UUID := gen_random_uuid();
    test_guild UUID := gen_random_uuid(); guild_admission UUID;
BEGIN
    INSERT INTO pj_accounts(account_id,external_sub) VALUES(acct,'party-test');
    FOR n IN 1..2 LOOP
        PERFORM pj_world_channel_heartbeat(jsonb_build_object('worker',workers[n],'zone','Parties','channel',n,
            'population',0,'capacity',16,'endpoint','127.0.0.1:778'||n,'draining',FALSE,'population_seq','1'));
    END LOOP;
    FOR n IN 1..10 LOOP
        ids[n] := gen_random_uuid();
        w := workers[1+(n%2)];
        INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch,chat_worker,chat_epoch)
            VALUES(ids[n],acct,'PartyTest'||n,'Test',1,w,1);
        leases[n] := jsonb_build_object('character_id',ids[n],'worker',w,'session_epoch','1');
    END LOOP;
    req := leases[1] || '{"action":"create"}';
    r := pj_party_command(key1,req);
    g := jsonb_build_object('group_id',r->>'group_id','expected_revision','1');
    IF r#>>'{group,version}' IS DISTINCT FROM '1' OR r#>>'{group,leader_character_id}' IS DISTINCT FROM ids[1]::TEXT
        OR pj_party_command(key1,req)->>'status' IS DISTINCT FROM 'REPLAYED'
        OR pj_party_command(key1,leases[2]||'{"action":"create"}')->>'status' IS DISTINCT FROM 'KEY_REUSED'
        THEN RAISE EXCEPTION 'party creation %',r; END IF;
    FOR n IN 2..3 LOOP
        r := pj_party_command(gen_random_uuid(),leases[1]||g||jsonb_build_object('action','invite','target',ids[n]));
        IF r->>'status' IS DISTINCT FROM 'COMMITTED' THEN RAISE EXCEPTION 'invite %',r; END IF;
        IF n=2 THEN invite2 := jsonb_build_object('action','accept','invite_id',r->>'invite_id');
        ELSE invite3 := jsonb_build_object('action','accept','invite_id',r->>'invite_id'); END IF;
    END LOOP;
    IF pj_party_command(gen_random_uuid(),leases[3]||g||invite2)->>'status' IS DISTINCT FROM 'INVALID_INVITE'
        OR pj_party_command(NULL,leases[2]||'{"action":"snapshot"}')#>>'{invites,0,invite_id}' IS DISTINCT FROM invite2->>'invite_id'
        THEN RAISE EXCEPTION 'invitation ownership'; END IF;
    r := pj_party_command(key2,leases[2]||g||invite2);
    IF r->>'revision' IS DISTINCT FROM '2'
        OR pj_party_command(key2,leases[2]||g||invite2)->>'status' IS DISTINCT FROM 'REPLAYED'
        OR pj_party_command(gen_random_uuid(),leases[3]||g||invite3)->>'status' IS DISTINCT FROM 'STALE'
        THEN RAISE EXCEPTION 'same revision race %',r; END IF;
    g := g||'{"expected_revision":"2"}';
    r := pj_party_command(gen_random_uuid(),leases[3]||g||invite3);
    IF r#>'{group,members}' IS DISTINCT FROM to_jsonb(ids[1:3])
        OR pj_party_command(key1,req)#>>'{group,revision}' IS DISTINCT FROM '3'
        THEN RAISE EXCEPTION 'ordered party or replay rolled back roster %',r; END IF;
    old_lease := leases[2];
    leases[2] := leases[2]||jsonb_build_object('worker',workers[2],'session_epoch','2');
    UPDATE pj_characters SET chat_worker=workers[2],session_epoch=2,chat_epoch=2 WHERE character_id=ids[2];
    IF pj_party_command(NULL,old_lease||'{"action":"snapshot"}')->>'status' IS DISTINCT FROM 'STALE_SESSION'
        OR pj_party_command(NULL,leases[2]||'{"action":"snapshot"}')->'group' IS DISTINCT FROM r->'group'
        THEN RAISE EXCEPTION 'travel changed party'; END IF;
    g := g||'{"expected_revision":"3"}';
    roster := (g->>'group_id')::UUID;
    r := pj_party_command_v1(NULL,leases[1]||'{"action":"snapshot"}');
    IF r->>'party_version' IS DISTINCT FROM '1' OR r->'guild_membership' IS DISTINCT FROM 'null'::JSONB
        OR r#>>'{group,group_id}' IS DISTINCT FROM roster::TEXT THEN RAISE EXCEPTION 'worker snapshot %',r; END IF;
    INSERT INTO pj_guilds(guild_id,guild_name,master_char_id) VALUES(test_guild,'PartyProjectionTest',ids[1]);
    INSERT INTO pj_guild_members(guild_id,character_id) VALUES(test_guild,ids[1]) RETURNING membership_id INTO guild_admission;
    IF pj_party_command_v1(NULL,leases[1]||'{"action":"snapshot"}')->>'guild_membership' IS DISTINCT FROM guild_admission::TEXT
        THEN RAISE EXCEPTION 'guild admission refresh'; END IF;
    DELETE FROM pj_guild_members WHERE character_id=ids[1];
    IF pj_party_command_v1(NULL,leases[1]||'{"action":"snapshot"}')->'guild_membership' IS DISTINCT FROM 'null'::JSONB
        THEN RAISE EXCEPTION 'guild admission invalidation'; END IF;
    PERFORM pj_chat_receive(workers[1],TRUE);
    PERFORM pj_chat_receive(workers[2],TRUE);
    IF pj_party_chat_send(workers[2],ids[1],1,roster,2,'old')->>'status' IS DISTINCT FROM 'DENIED'
        OR pj_party_chat_send(workers[1],ids[4],1,roster,3,'outsider')->>'status' IS DISTINCT FROM 'DENIED'
        OR pj_party_chat_send(workers[2],ids[1],1,roster,3,'group')->>'queued' IS DISTINCT FROM '3'
        THEN RAISE EXCEPTION 'party send'; END IF;
    IF pj_chat_receive(workers[2])->'messages'<>'[]'::JSONB THEN RAISE EXCEPTION 'legacy party leak'; END IF;
    r := pj_chat_receive(workers[2],TRUE);
    IF jsonb_array_length(r->'messages')<>3 OR r#>>'{messages,0,party}' IS DISTINCT FROM roster::TEXT
        OR r#>>'{messages,0,party_revision}' IS DISTINCT FROM '3' THEN RAISE EXCEPTION 'party delivery %',r; END IF;
    anchor := '{"zone_id":"Parties","channel_id":2,"location":[1,2,3],"rotation":[0,0,0],"session_epoch":"1"}'::JSONB;
    reservation := g||jsonb_build_object('worker',workers[2],'requester_char_id',ids[1],'session_epoch','1',
        'lifetime_seconds',120,'dungeon_id','PartyTest','members',jsonb_build_object(
            ids[1]::TEXT,anchor,ids[2]::TEXT,anchor||'{"session_epoch":"2"}',ids[3]::TEXT,anchor));
    IF pj_party_dungeon_allocate(gen_random_uuid(),reservation)->>'status' IS DISTINCT FROM 'UNAVAILABLE'
        OR pj_party_dungeon_allocate(gen_random_uuid(),reservation||'{"expected_revision":"1"}')->>'status' IS DISTINCT FROM 'STALE_PARTY'
        OR pj_party_dungeon_allocate(gen_random_uuid(),reservation-'group_id')->>'status' IS DISTINCT FROM 'STALE_PARTY'
        OR pj_party_dungeon_allocate(gen_random_uuid(),reservation #- ARRAY['members',ids[2]::TEXT])->>'status' IS DISTINCT FROM 'STALE_PARTY'
        THEN RAISE EXCEPTION 'dungeon roster mismatch'; END IF;
    UPDATE pj_characters SET chat_worker=workers[1] WHERE character_id=ids[3];
    IF pj_party_dungeon_allocate(instance,reservation)->>'status' IS DISTINCT FROM 'STALE_SESSION'
        OR EXISTS (SELECT 1 FROM pj_dungeon_instances WHERE instance_id=instance)
        THEN RAISE EXCEPTION 'cross-worker dungeon allocated'; END IF;
    PERFORM pj_party_chat_send(workers[2],ids[1],1,roster,3,'cross-worker');
    IF pj_chat_receive(workers[1],TRUE)#>>'{messages,0,recipient}' IS DISTINCT FROM ids[3]::TEXT
        OR jsonb_array_length(pj_chat_receive(workers[2],TRUE)->'messages')<>2
        THEN RAISE EXCEPTION 'cross-worker party chat'; END IF;
    UPDATE pj_characters SET chat_worker=workers[2] WHERE character_id=ids[3];
    PERFORM pj_dungeon_heartbeat(gen_random_uuid(),'127.0.0.1:18081','PartyTest');
    r := pj_party_dungeon_allocate(instance,reservation);
    IF r->>'status' IS DISTINCT FROM 'RESERVED' THEN RAISE EXCEPTION 'complete roster reservation %',r; END IF;
    r := pj_party_dungeon_allocate(instance,reservation);
    IF r->>'status' IS DISTINCT FROM 'RESERVED' OR (SELECT count(*) FROM pj_dungeon_members WHERE instance_id=instance)<>3
        THEN RAISE EXCEPTION 'complete roster reservation replay %',r; END IF;
    PERFORM pj_party_chat_send(workers[2],ids[1],1,roster,3,'delayed');
    IF pj_party_command(gen_random_uuid(),leases[2]||g||jsonb_build_object('action','kick','target',ids[3]))->>'status'
        IS DISTINCT FROM 'DENIED' THEN RAISE EXCEPTION 'nonleader kicked'; END IF;
    r := pj_party_command(gen_random_uuid(),leases[1]||g||jsonb_build_object('action','invite','target',ids[4]));
    r := pj_party_command(gen_random_uuid(),leases[1]||g||jsonb_build_object('action','transfer','target',ids[2]));
    IF pj_chat_receive(workers[2],TRUE)->>'filtered' IS DISTINCT FROM '3'
        THEN RAISE EXCEPTION 'delayed party message crossed leadership revision'; END IF;
    IF r#>>'{group,leader_character_id}' IS DISTINCT FROM ids[2]::TEXT
        OR pj_party_command(NULL,leases[4]||'{"action":"snapshot"}')->'invites'<>'[]'::JSONB
        THEN RAISE EXCEPTION 'leader change %',r; END IF;
    r := pj_party_command(gen_random_uuid(),leases[2]||g||'{"action":"leave","expected_revision":"4"}');
    IF r->>'revision' IS DISTINCT FROM '5' OR r->'group'<>'null'::JSONB
        OR pj_party_command(NULL,leases[1]||'{"action":"snapshot"}')#>>'{group,leader_character_id}' IS DISTINCT FROM ids[1]::TEXT
        THEN RAISE EXCEPTION 'leader succession %',r; END IF;
    r := pj_party_command(gen_random_uuid(),leases[1]||g||jsonb_build_object('action','kick','target',ids[3],'expected_revision','5'));
    IF r#>'{group,members}' IS DISTINCT FROM to_jsonb(ids[1:1]) THEN RAISE EXCEPTION 'kick %',r; END IF;
    r := pj_party_command(gen_random_uuid(),leases[1]||g||'{"action":"leave","expected_revision":"6"}');
    IF r#>>'{tombstone,deleted}' IS DISTINCT FROM 'true' OR r#>>'{tombstone,revision}' IS DISTINCT FROM '7'
        OR r#>'{tombstone,members}'<>'[]'::JSONB OR r#>'{tombstone,leader_character_id}'<>'null'::JSONB
        THEN RAISE EXCEPTION 'final departure %',r; END IF;
    r := pj_party_command(gen_random_uuid(),leases[1]||'{"action":"create"}');
    alt := jsonb_build_object('group_id',r->>'group_id','expected_revision','1');
    IF alt->>'group_id'=g->>'group_id' THEN RAISE EXCEPTION 'party ID reused'; END IF;
    PERFORM pj_set_chat_block(ids[10],1,1,ids[1],TRUE);
    IF pj_party_command(gen_random_uuid(),leases[1]||alt||jsonb_build_object('action','invite','target',ids[10]))
        ->>'status' IS DISTINCT FROM 'DENIED' THEN RAISE EXCEPTION 'blocked invite'; END IF;
    PERFORM pj_set_chat_block(ids[10],1,2,ids[1],FALSE);
    r := pj_party_command(gen_random_uuid(),leases[1]||alt||jsonb_build_object('action','invite','target',ids[10]));
    UPDATE pj_party_invites SET expires_at=clock_timestamp() WHERE invitee=ids[10];
    IF pj_party_command(gen_random_uuid(),leases[10]||alt||jsonb_build_object('action','accept','invite_id',r->>'invite_id'))
        ->>'status' IS DISTINCT FROM 'INVALID_INVITE' THEN RAISE EXCEPTION 'expired invitation'; END IF;
    -- Another leader can invite the same character, but only one acceptance
    -- can claim the character and it consumes the entire old inbox.
    r := pj_party_command(gen_random_uuid(),leases[9]||'{"action":"create"}');
    g := jsonb_build_object('group_id',r->>'group_id','expected_revision','1');
    r := pj_party_command(gen_random_uuid(),leases[9]||g||jsonb_build_object('action','invite','target',ids[2]));
    IF r->>'status' IS DISTINCT FROM 'COMMITTED' THEN RAISE EXCEPTION 'competing invite %',r; END IF;
    invite2 := jsonb_build_object('action','accept','invite_id',r->>'invite_id');
    FOR n IN 2..8 LOOP
        alt := alt||jsonb_build_object('expected_revision',(n-1)::TEXT);
        r := pj_party_command(gen_random_uuid(),leases[1]||alt||jsonb_build_object('action','invite','target',ids[n]));
        r := pj_party_command(gen_random_uuid(),leases[n]||alt||jsonb_build_object('action','accept','invite_id',r->>'invite_id'));
        IF r->>'revision' IS DISTINCT FROM n::TEXT THEN RAISE EXCEPTION 'seat % %',n,r; END IF;
    END LOOP;
    IF pj_party_command(gen_random_uuid(),leases[2]||g||invite2)->>'status' IS DISTINCT FROM 'ALREADY_MEMBER'
        OR EXISTS (SELECT 1 FROM pj_party_invites WHERE invitee=ids[2]) THEN RAISE EXCEPTION 'double membership'; END IF;
    IF pj_party_command(gen_random_uuid(),leases[1]||alt||jsonb_build_object('action','invite','target',ids[10],'expected_revision','8'))
        ->>'status' IS DISTINCT FROM 'FULL' THEN RAISE EXCEPTION 'party overflow'; END IF;
END;
$$;
`);
const partySnapshot = () => result(`SELECT pj_party_view(character_id) AS result FROM pj_characters
    WHERE char_name='PartyTest2'`, []);
const persistedRoster = await partySnapshot();
assert.equal(persistedRoster.group.members.length, 8);

// Schema 037 is opt-in. Direct inserts stay available to external provisioners.
const starterOwner = id(37001), starterHero = id(37002), externalHero = id(37003);
const createStarter = (owner = starterOwner, hero = starterHero, name = 'Starter hero', job = 'Spellblade') =>
    result('SELECT pj_create_character_with_starter_kit($1,$2,$3,$4) AS result', [owner, hero, name, job]);
const starterInventory = (hero = starterHero, epoch = '1') => result('SELECT pj_online_inventory($1,$2) AS result', [hero, epoch]);
const starterPrincipal = 'nakama:' + starterOwner;
const starterLogin = async () => {
    const lease = { zone: 'Outfit', channel: 1, worker: id(37006), endpoint: '127.0.0.1:7798', population: 0, capacity: 8, draining: false };
    assert.equal((await pingWorld(lease)).status, 'OK');
    const ticket = await result('SELECT pj_issue_world_login($1,$2,$3,$4) AS result',
        [starterPrincipal, starterHero, lease.zone, lease.channel]);
    assert.equal(ticket.status, 'OK');
    const login = await redeemWorld(ticket.ticket, {zone: lease.zone, channel: lease.channel, worker: lease.worker});
    assert.equal(login.status, 'OK');
    assert.equal(login.character, starterHero);
    return login;
};
assert.equal(await result(`SELECT NOT prosecdef AND NOT EXISTS (
    SELECT FROM aclexplode(coalesce(proacl, acldefault('f', proowner))) WHERE grantee = 0 AND privilege_type = 'EXECUTE'
    ) AS result FROM pg_proc WHERE oid = 'pj_create_character_with_starter_kit(uuid,uuid,text,text)'::regprocedure`, []), true);

// Fail on the last piece. Neither the new account nor any partial inventory may survive.
const provision = () => db.transaction(async tx => {
    await tx.query('INSERT INTO pj_accounts(account_id, external_sub) VALUES ($1,$2)', [starterOwner, starterPrincipal]);
    const created = await tx.query('SELECT pj_create_character_with_starter_kit($1,$2,$3,$4) AS hero',
        [starterOwner, starterHero, 'Starter hero', 'Spellblade']);
    assert.equal(created.rows[0].hero, starterHero);
});
await db.exec("ALTER TABLE pj_inventory_items ADD CONSTRAINT reject_spare CHECK (definition_id <> 'Spellblade.Calista.HalfMantle')");
await assert.rejects(provision(), /reject_spare/);
await db.exec('ALTER TABLE pj_inventory_items DROP CONSTRAINT reject_spare');
assert.equal(await result(`SELECT NOT EXISTS (SELECT FROM pj_accounts WHERE account_id = $1)
    AND NOT EXISTS (SELECT FROM pj_characters WHERE character_id = $2)
    AND NOT EXISTS (SELECT FROM pj_inventory_items WHERE owner_character_id = $2) AS result`, [starterOwner, starterHero]), true);
await assert.rejects(createStarter(), { code: '22023' });
await provision();
assert.equal((await starterInventory()).status, 'CONFLICT'); // Creating the character does not open a session.
const firstLogin = await starterLogin();
assert.equal(firstLogin.epoch, '1');
const starter = await starterInventory();
assert.deepEqual(firstLogin.items, starter.items);
assert.equal(starter.status, 'OK');
assert.equal(starter.class, 'Spellblade');
assert.equal(starter.inventory_revision, '1');
assert.equal(new Set(starter.items.map(i => i.id)).size, 7);
for (const i of starter.items) assert.match(i.id, /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/);
assert.deepEqual(starter.items.map(({id, ...fields}) => fields), [
    ['Spellblade.Starter', 1], ['Spellblade.Calista.Chest', 3], ['Spellblade.Calista.Hands', 4],
    ['Spellblade.Calista.Legs', 5], ['Spellblade.Calista.Feet', 6], ['Spellblade.Calista.Back', 8],
    ['Spellblade.Calista.HalfMantle', 0]
].map(([definition, equipped_slot], order) => ({definition, equipped_slot, order, scope: 'CHAR_INV', count: 1, version: 1, level: 1})));
await assert.rejects(createStarter(), { code: '23505' });
await assert.rejects(createStarter(account, starterHero, 'Other owner'), { code: '23505' });
await assert.rejects(createStarter(starterOwner, externalHero), { code: '23505' });
await assert.rejects(createStarter(starterOwner, externalHero, 'External hero', 'Unknown'), { code: '22023' });
await assert.rejects(createStarter(starterOwner, '00000000-0000-0000-0000-000000000000', 'Invalid'), { code: '22023' });
await assert.rejects(db.transaction(async tx => {
    await tx.query("UPDATE pj_accounts SET status = 'SUSPENDED' WHERE account_id = $1", [starterOwner]);
    await tx.query("SELECT pj_create_character_with_starter_kit($1,$2,'External hero','Spellblade')", [starterOwner, externalHero]);
}), /An active account is required/);
await assert.rejects(db.transaction(async tx => {
    await tx.exec('ALTER TABLE pj_characters ALTER COLUMN inventory_capacity SET DEFAULT 6');
    await tx.query("SELECT pj_create_character_with_starter_kit($1,$2,'External hero','Spellblade')", [starterOwner, externalHero]);
}), /Incomplete starter inventory/);
assert.deepEqual(await starterInventory(), starter);

// Empty and externally provisioned characters must never be repaired on read, retry or migration replay.
await exec(`INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
    VALUES ($1,$2,'External hero','Greatsword',1)`, [externalHero, starterOwner]);
// Changing an existing character's job cannot open the new-character grant path.
await exec("UPDATE pj_characters SET class_id = 'Spellblade' WHERE character_id = $1", [externalHero]);
await assert.rejects(createStarter(starterOwner, externalHero, 'External hero'), { code: '23505' });
assert.deepEqual((await starterInventory(externalHero)).items, []);
await exec(`INSERT INTO pj_inventory_items(item_instance_id,owner_character_id,owner_scope,definition_id,slot_index,equipped_slot)
    VALUES ($1,$2,'CHAR_INV','Spellblade.Starter',0,1)`, [id(37004), externalHero]);
const unequip = await result('SELECT pj_online_equipment_edit($1,$2) AS result', [id(37005), {
    character_id: starterHero, session_epoch: '1', item: starter.items[1].id, definition: 'Spellblade.Calista.Chest',
    version: 1, slot: 3, equip: false
}]);
assert.equal(unequip.status, 'COMMITTED');
const beforeSwap = await starterInventory();
assert.equal(beforeSwap.items[1].equipped_slot, 0);
assert.equal(beforeSwap.inventory_revision, '2');

// A stale swap and a failure after clearing the old back slot must both keep
// ownership, equipment and revisions intact. Retrying the same key can commit.
const [cloak, mantle] = starter.items.slice(5);
const swap = { character_id: starterHero, session_epoch: '1', item: mantle.id, definition: mantle.definition,
    version: mantle.version, slot: 8, equip: true, expected_slot_item: cloak.id };
const swapSQL = 'SELECT pj_online_equipment_edit($1,$2) AS result';
const swapKey = id(37007);
assert.equal((await result(swapSQL, [swapKey, {...swap, expected_slot_item: mantle.id}])).status, 'CONFLICT');
assert.deepEqual(await starterInventory(), beforeSwap);
await assert.rejects(db.transaction(async tx => {
    await tx.exec(`ALTER TABLE pj_inventory_items ADD CONSTRAINT reject_mantle_equip
        CHECK (definition_id <> 'Spellblade.Calista.HalfMantle' OR equipped_slot IS NULL)`);
    await tx.query(swapSQL, [swapKey, swap]);
}), /reject_mantle_equip/);
assert.deepEqual(await starterInventory(), beforeSwap);
assert.equal((await result(swapSQL, [swapKey, swap])).status, 'COMMITTED');
assert.equal((await result(swapSQL, [swapKey, swap])).status, 'REPLAYED');
const swapped = await starterInventory();
assert.equal(swapped.inventory_revision, '3');
assert.deepEqual(swapped.items, starter.items.map((item, order) =>
    ({...item, equipped_slot: [1, 0, 4, 5, 6, 0, 8][order]})));
const advancement = await result('SELECT pj_online_advancement($1,$2) AS result', [id(37008), {
    character_id: starterHero, session_epoch: '1', class: starter.class,
    expected_profile_revision: swapped.profile_revision, advancement: 'Test.Specialization'
}]);
assert.equal(advancement.status, 'COMMITTED');
const persistedStarter = await starterInventory();
assert.deepEqual(persistedStarter.items, swapped.items);
assert.equal(persistedStarter.inventory_revision, swapped.inventory_revision);
await db.exec(await readFile(new URL('037_character_starter_kit.sql', migrations), 'utf8'));

await db.close();
db = new PGlite(testDataPath);
await assert.rejects(createStarter(), { code: '23505' });
const relogin = await starterLogin();
assert.equal(relogin.epoch, '2');
assert.deepEqual(relogin.items, persistedStarter.items);
assert.deepEqual(await starterInventory(starterHero, relogin.epoch), persistedStarter);
assert.equal((await result(swapSQL, [swapKey, swap])).status, 'CONFLICT');
await assert.rejects(createStarter(starterOwner, externalHero, 'External hero'), { code: '23505' });
assert.deepEqual((await starterInventory(externalHero)).items.map(i => i.id), [id(37004)]);
console.log('Starter equipment and spare, atomic creation and swap rollback, class changes, GUIDs and no regrant after relogin passed');
assert.deepEqual(await partySnapshot(), persistedRoster);
console.log('Opt-in party roster RPC, invitations, transfers, session replacement, replay, revisions, restart and tombstones passed');
await db.close();
console.log('Earned quest RPC preserves the lease fence for direct edits and replays immutable progress once after restart');
console.log('Nakama reward RPC envelope maps to the same committed SQL receipt across replay and restart');
console.log('Profile, auction, field boss, mail, online dungeon, channel lease, equipment, crafting, quest claim, maintenance and restart replay checks passed');
