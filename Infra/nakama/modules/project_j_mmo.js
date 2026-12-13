// Internal Project J commands. Nakama authenticates the Runtime HTTP Key
// before dispatch and these handlers explicitly reject user sessions.
function InitModule(ctx, logger, nk, initializer) {
    initializer.registerRpc("j_health", rpcHealth);
    initializer.registerRpc("j_profile_acquire_session", rpcAcquireSession);
    initializer.registerRpc("j_profile_save", rpcSaveProfile);
    initializer.registerRpc("j_auction_buyout", rpcAuctionBuyout);
    initializer.registerRpc("j_world_commerce", rpcWorldCommerce);
    initializer.registerRpc("j_reward_boss", rpcBossReward);
    initializer.registerRpc("j_mail_inbox", rpcMailInbox);
    initializer.registerRpc("j_mail_claim", rpcClaimMail);
    initializer.registerRpc("j_world_login_ticket", rpcWorldLoginTicket);
    initializer.registerRpc("j_world_redeem_login", rpcWorldRedeemLogin);
    initializer.registerRpc("j_world_channel_heartbeat", rpcWorldChannelHeartbeat);
    initializer.registerRpc("j_world_region_transfer", rpcWorldRegionTransfer);
    initializer.registerRpc("j_world_region_approach", rpcWorldRegionApproach);
    initializer.registerRpc("j_world_region_boundary", rpcWorldRegionBoundary);
    initializer.registerRpc("j_world_region_engagement", rpcWorldRegionEngagement);
    initializer.registerRpc("j_world_channel_list", rpcWorldChannelList);
    initializer.registerRpc("j_world_inventory", rpcWorldInventory);
    initializer.registerRpc("j_world_bag_edit", rpcWorldBagEdit);
    initializer.registerRpc("j_world_equipment_edit", rpcWorldEquipmentEdit);
    initializer.registerRpc("j_world_craft_commit", rpcWorldCraftCommit);
    initializer.registerRpc("j_world_quest_edit", rpcWorldQuestEdit);
    initializer.registerRpc("j_world_advancement", rpcWorldAdvancement);
    initializer.registerRpc("j_world_quest_progress", rpcWorldQuestProgress);
    initializer.registerRpc("j_world_hunt", rpcWorldHunt);
    initializer.registerRpc("j_world_quest_history", rpcWorldQuestHistory);
    initializer.registerRpc("j_world_set_chat_block", rpcWorldSetChatBlock);
    initializer.registerRpc("j_world_chat_send", rpcWorldChatSend);
    initializer.registerRpc("j_world_chat_receive", rpcWorldChatReceive);
    // Nakama 3.25 resolves handlers from direct InitModule statements.
    // Enforce opt-in at the authenticated RPC boundary below.
    initializer.registerRpc("j_world_party", rpcWorldParty);
    initializer.registerRpc("j_world_market_page", rpcWorldMarketPage);
    initializer.registerRpc("j_dungeon_clear", rpcDungeonClear);
    initializer.registerRpc("j_dungeon_allocate", rpcDungeonAllocate);
    initializer.registerRpc("j_dungeon_status", rpcDungeonStatus);
    initializer.registerRpc("j_dungeon_heartbeat", rpcDungeonHeartbeat);
    initializer.registerRpc("j_dungeon_worker_admission", rpcDungeonWorkerAdmission);
    initializer.registerRpc("j_dungeon_acknowledge", rpcDungeonAcknowledge);
    initializer.registerRpc("j_world_channel_route", rpcWorldChannelRoute);
    initializer.registerRpc("j_world_player_route", rpcWorldPlayerRoute);
    initializer.registerRpc("j_security_report_violation", rpcSecurityReportViolation);
    initializer.registerRpc("j_maintenance_prune_receipts", rpcMaintenancePruneReceipts);
    logger.info("Project J Nakama MMO module initialized.");
}

function rpcHealth(ctx, logger, nk, payload) {
    return JSON.stringify({ ok: true, service: "project_j_nakama", ts: Date.now() });
}

function readServerRequest(ctx, nk, payload) {
    if (ctx.userId) throw Error("Server RPC requires runtime authentication");
    if (!payload || payload.length > 65536) throw Error("Invalid command payload");
    var input = JSON.parse(payload);
    if (!input || typeof input !== "object" || Array.isArray(input)) throw Error("Invalid command payload");
    if (Object.prototype.hasOwnProperty.call(input, "payload_b64")) {
        if (input.schema_version !== 1 || typeof input.payload_b64 !== "string") throw Error("Unsupported command schema");
        var intent = JSON.parse(nk.binaryToString(nk.base64Decode(input.payload_b64)));
        if (!intent || typeof intent !== "object" || Array.isArray(intent)
            || Object.prototype.hasOwnProperty.call(intent, "idempotency_key")) throw Error("Invalid command intent");
        intent.idempotency_key = input.idempotency_key;
        return intent;
    }
    return input;
}

function readId(input) {
    if (typeof input !== "string" || !/^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$/i.test(input)
        || /^0{8}(-0{4}){3}-0{12}$/.test(input)) throw Error("Invalid identifier");
    return input.toLowerCase();
}

function readRevision(input) {
    if (typeof input === "number" && Number.isSafeInteger(input)) input = String(input);
    if (typeof input !== "string" || !/^[1-9][0-9]{0,18}$/.test(input)
        || (input.length === 19 && input > "9223372036854775807")) throw Error("Invalid revision or epoch");
    return input;
}

function runCommand(nk, sql, args) {
    var rows = nk.sqlQuery(sql, args);
    if (!rows || rows.length !== 1 || typeof rows[0].result !== "string") throw Error("Missing command result");
    return rows[0].result;
}

function rpcAcquireSession(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var rows = nk.sqlQuery(
        "UPDATE pj_characters SET session_epoch = session_epoch + 1, updated_at = NOW() " +
        "WHERE character_id = $1::uuid AND account_id = $2::uuid " +
        "RETURNING character_id, class_id, level, xp::text AS xp, last_zone_id, last_channel_id, pos_x, pos_y, pos_z, yaw, " +
        "revision::text AS revision, session_epoch::text AS session_epoch",
        [readId(req.character_id), readId(req.account_id)]
    );
    return JSON.stringify(rows && rows.length === 1
        ? { status: "OK", character: rows[0] } : { status: "REJECTED" });
}

function rpcSaveProfile(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var key = readId(req.idempotency_key);
    if (!Number.isInteger(req.level) || req.level < 1 || req.level > 2147483647
        || typeof req.last_zone_id !== "string" || !req.last_zone_id || req.last_zone_id.length > 64
        || !Number.isInteger(req.last_channel_id) || req.last_channel_id < 1 || req.last_channel_id > 2147483647
        || ![req.pos_x, req.pos_y, req.pos_z, req.yaw].every(function (value) {
            return Number.isFinite(value) && Math.abs(value) <= 1000000000;
        })) throw Error("Invalid profile state");
    var intent = {
        character_id: readId(req.character_id),
        session_epoch: readRevision(req.session_epoch),
        expected_revision: readRevision(req.expected_revision),
        level: req.level,
        xp: req.xp === 0 || req.xp === "0" ? "0" : readRevision(req.xp),
        last_zone_id: req.last_zone_id,
        last_channel_id: req.last_channel_id,
        pos_x: req.pos_x, pos_y: req.pos_y, pos_z: req.pos_z, yaw: req.yaw
    };
    return runCommand(nk, "SELECT pj_save_profile($1::uuid, $2::jsonb)::text AS result", [key, JSON.stringify(intent)]);
}

function rpcWorldParty(ctx, logger, nk, payload) {
    var r = readServerRequest(ctx, nk, payload);
    if (!ctx.env || ctx.env.PROJECT_J_PARTY_API !== "1") return JSON.stringify({status:"DISABLED"});
    var action = r.action;
    if (["snapshot", "create", "invite", "accept", "leave", "kick", "transfer"].indexOf(action) < 0)
        throw Error("Invalid party action");
    var intent = { action: action, worker: readId(r.worker), character_id: readId(r.character_id),
        session_epoch: readRevision(r.session_epoch) };
    if (action !== "snapshot" && action !== "create") {
        intent.group_id = readId(r.group_id);
        intent.expected_revision = readRevision(r.expected_revision);
    }
    if (action === "invite" || action === "kick" || action === "transfer")
        intent.target = readId(r.target);
    if (action === "accept") intent.invite_id = readId(r.invite_id);
    return runCommand(nk, r.party_version === 1 ? "SELECT pj_party_command_v1($1::uuid,$2::jsonb)::text AS result"
        : "SELECT pj_party_command($1::uuid,$2::jsonb)::text AS result",
        [action === "snapshot" ? null : readId(r.idempotency_key), JSON.stringify(intent)]);
}

function rpcWorldChatSend(ctx, logger, nk, payload) {
    var r = readServerRequest(ctx, nk, payload);
    if (["world","whisper","guild","guild_member","party"].indexOf(r.kind) < 0 || typeof r.message !== "string" ||
        !r.message.length || r.message.length > 512 || r.message.indexOf("\u0000") >= 0) throw Error("Invalid chat");
    if (r.kind === "party") {
        if (r.party_version !== 1 || !ctx.env || ctx.env.PROJECT_J_PARTY_API !== "1") throw Error("Invalid chat");
        return runCommand(nk, "SELECT pj_party_chat_send($1::uuid,$2::uuid,$3::bigint,$4::uuid,$5::bigint,$6::text)::text AS result",
            [readId(r.worker),readId(r.character_id),readRevision(r.session_epoch),readId(r.target),
                readRevision(r.expected_revision),r.message]);
    }
    return runCommand(nk, "SELECT pj_chat_send($1::uuid,$2::uuid,$3::bigint,$4::text,$5::uuid,$6::text)::text AS result",
        [readId(r.worker),readId(r.character_id),readRevision(r.session_epoch),r.kind,
            r.kind === "world" ? null : readId(r.target),r.message]);
}

function rpcWorldChatReceive(ctx, logger, nk, payload) {
    var r = readServerRequest(ctx, nk, payload);
    if (r.party_version === 1 && ctx.env && ctx.env.PROJECT_J_PARTY_API === "1")
        return runCommand(nk, "SELECT pj_chat_receive($1::uuid,TRUE)::text AS result", [readId(r.worker)]);
    return runCommand(nk, "SELECT pj_chat_receive($1::uuid)::text AS result", [readId(r.worker)]);
}

function rpcWorldMarketPage(ctx, logger, nk, payload) {
    var r = readServerRequest(ctx, nk, payload);
    if (["auction","bank","bag"].indexOf(r.kind) < 0 || typeof r.search !== "string" || r.search.length > 64)
        throw Error("Invalid market request");
    return runCommand(nk, "SELECT pj_market_page($1::uuid,$2::bigint,$3::text,$4::text,$5::bigint,$6::uuid)::text AS result",
        [readId(r.character_id),readRevision(r.session_epoch),r.kind,r.search,
            r.after_price === "0" ? "0" : readRevision(r.after_price), r.after_id ? readId(r.after_id) : null]);
}

function rpcWorldCommerce(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var intent = { character_id: readId(req.character_id), session_epoch: readRevision(req.session_epoch), kind: req.kind };
    if (req.kind === "list") {
        intent.item = readId(req.item);
        intent.price = readRevision(req.price);
        intent.expected_inventory_revision = readRevision(req.expected_inventory_revision);
        if (!Number.isInteger(req.duration) || req.duration < 60 || req.duration > 172800) throw Error("Invalid auction duration");
        intent.duration = req.duration;
    } else if (req.kind === "withdraw") {
        intent.guild = readId(req.guild);
        intent.expected_revision = readRevision(req.expected_revision);
        if (!Number.isInteger(req.slot) || req.slot < 0 || req.slot >= 256) throw Error("Invalid bank slot");
        intent.slot = req.slot;
    } else throw Error("Unknown commerce operation");
    return runCommand(nk, "SELECT pj_online_commerce($1::uuid, $2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function rpcAuctionBuyout(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var intent = {
        listing_id: readId(req.listing_id),
        buyer_char_id: readId(req.buyer_char_id),
        session_epoch: readRevision(req.session_epoch),
        expected_revision: readRevision(req.expected_revision)
    };
    return runCommand(nk, "SELECT pj_auction_buyout($1::uuid, $2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function rpcDungeonAllocate(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var instanceId = readId(req.instance_id);
    if (req.idempotency_key && readId(req.idempotency_key) !== instanceId) throw Error("Mismatched reservation identifier");
    if (typeof req.dungeon_id !== "string" || typeof req.lifetime_seconds !== "number"
        || !Number.isInteger(req.lifetime_seconds) || !req.members || typeof req.members !== "object"
        || Array.isArray(req.members)) throw Error("Invalid dungeon reservation");
    var members = {};
    var characterIds = Object.keys(req.members);
    if (characterIds.length === 0 || characterIds.length > 40) throw Error("Invalid party size");
    characterIds.forEach(function (characterId) {
        var normalized = readId(characterId);
        if (Object.prototype.hasOwnProperty.call(members, normalized)) throw Error("Duplicate party member");
        members[normalized] = req.members[characterId];
    });
    var intent = {
        dungeon_id: req.dungeon_id,
        lifetime_seconds: req.lifetime_seconds,
        requester_char_id: readId(req.requester_char_id),
        session_epoch: readRevision(req.session_epoch),
        members: members
    };
    if (req.party_version != null) {
        if (req.party_version !== 1 || !ctx.env || ctx.env.PROJECT_J_PARTY_API !== "1")
            return JSON.stringify({status:"DISABLED"});
        intent.worker = readId(req.worker);
        if (req.group_id != null) {
            intent.group_id = readId(req.group_id);
            intent.expected_revision = readRevision(req.expected_revision);
        }
        return runCommand(nk, "SELECT pj_party_dungeon_allocate($1::uuid,$2::jsonb)::text AS result", [instanceId, JSON.stringify(intent)]);
    }
    return runCommand(nk, "SELECT pj_dungeon_allocate($1::uuid, $2::jsonb)::text AS result", [instanceId, JSON.stringify(intent)]);
}

function rpcBossReward(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var defeatId = readId(req.defeat_id);
    var characterId = readId(req.character_id);
    if (!Array.isArray(req.items) || req.items.length > 40) throw Error("Invalid reward items");
    var items = req.items.map(function (item) {
        if (!item || typeof item.definition_id !== "string" || item.definition_id.length < 1 || item.definition_id.length > 64
            || !Number.isInteger(item.quantity) || item.quantity < 1 || item.quantity > 2147483647) throw Error("Invalid reward item");
        var result = { definition_id: item.definition_id, quantity: item.quantity };
        // Legacy outbox payloads omitted the field. Preserve their receipt shape on replay.
        if (item.definition_version !== undefined) {
            if (!Number.isInteger(item.definition_version) || item.definition_version < 1
                || item.definition_version > 2147483647) throw Error("Invalid reward definition version");
            result.definition_version = item.definition_version;
        }
        return result;
    });
    var gold = req.gold === 0 || req.gold === "0" ? "0" : readRevision(req.gold);
    return runCommand(nk, "SELECT pj_grant_boss_reward($1::uuid, $2::uuid, $3::jsonb)::text AS result",
        [defeatId, characterId, JSON.stringify({ gold: gold, items: items })]);
}

function rpcMailInbox(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var limit = req.limit === undefined ? 50 : req.limit;
    if (!Number.isInteger(limit) || limit < 1 || limit > 100) throw Error("Invalid mail page size");
    return runCommand(nk, "SELECT pj_mail_inbox($1::uuid, $2::bigint, $3::uuid, $4::integer)::text AS result",
        [readId(req.character_id), readRevision(req.session_epoch), req.cursor == null ? null : readId(req.cursor), limit]);
}

function rpcClaimMail(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var intent = {
        character_id: readId(req.character_id),
        mail_id: readId(req.mail_id),
        session_epoch: readRevision(req.session_epoch)
    };
    return runCommand(nk, "SELECT pj_claim_mail($1::uuid, $2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function readWorldZone(value) {
    if (typeof value !== "string" || !/^[A-Za-z0-9_]{1,64}$/.test(value)) throw Error("Invalid world zone");
    return value;
}

function readWorldChannel(value) {
    if (!Number.isInteger(value) || value < 1 || value > 2147483647) throw Error("Invalid world channel");
    return value;
}

function rpcWorldLoginTicket(ctx, logger, nk, payload) {
    if (!ctx.userId || !payload || payload.length > 2048) throw Error("A Nakama player session is required");
    var req = JSON.parse(payload);
    return runCommand(nk, "SELECT pj_issue_player_exact_login($1, $2::uuid, $3, $4)::text AS result",
        ["nakama:" + readId(ctx.userId), readId(req.character_id), readWorldZone(req.zone), readWorldChannel(req.channel)]);
}

function rpcWorldPlayerRoute(ctx, logger, nk, payload) {
    if (!ctx.userId || !payload || payload.length > 2048) throw Error("A Nakama player session is required");
    var req = JSON.parse(payload);
    var slot = req.slot == null ? null : readRevision(req.slot);
    return runCommand(nk, "SELECT pj_player_channel_route($1,$2::uuid,$3,$4,$5::bigint,$6)::text AS result",
        ["nakama:" + readId(ctx.userId), readId(req.character_id), readWorldZone(req.zone),
            readWorldChannel(req.channel), slot, req.cancel === true]);
}

function rpcWorldRedeemLogin(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var intent = { ticket: readId(req.ticket), zone: readWorldZone(req.zone), channel: readWorldChannel(req.channel), worker: readId(req.worker) };
    if (req.region_version === 1) intent.region_version = 1;
    if (req.population_seq != null) intent.population_seq = readRevision(req.population_seq);
    if (req.return_character != null) intent.return_character = readId(req.return_character);
    if (req.dungeon_instance != null) intent.dungeon_instance = readId(req.dungeon_instance);
    if (req.return_nonce != null) {
        if (!Number.isFinite(req.return_expires) || req.return_expires <= 0 || !intent.return_character) throw Error("Invalid return expiry");
        intent.return_nonce = readId(req.return_nonce);
        intent.return_expires = req.return_expires;
        if (req.return_instance != null) intent.return_instance = readId(req.return_instance);
    }
    var result = runCommand(nk, "SELECT pj_redeem_region_login($1::jsonb)::text AS result", [JSON.stringify(intent)]);
    var reason = JSON.parse(result).reason;
    if (reason) logger.warn("World login rejected: %s", reason);
    return result;
}

function rpcWorldChannelHeartbeat(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (typeof req.endpoint !== "string" || !/^[A-Za-z0-9.\-:\[\]]{3,256}$/.test(req.endpoint)
        || !Number.isInteger(req.population) || req.population < 0 || req.population > 2147483647
        || !Number.isInteger(req.capacity) || req.capacity < 1 || req.capacity > 2147483647
        || typeof req.draining !== "boolean") throw Error("Invalid channel heartbeat");
    var intent = { zone: readWorldZone(req.zone), channel: readWorldChannel(req.channel), worker: readId(req.worker),
        endpoint: req.endpoint, population: req.population, capacity: req.capacity, draining: req.draining,
        is_dungeon: req.is_dungeon === true };
    if (req.population_seq != null) intent.population_seq = readRevision(req.population_seq);
    if (req.region_version === 1) intent.region_version = 1;
    if (req.live_cut_version != null || req.live_cut_id != null || req.live_cut_ack != null ||
        req.released_recoveries != null || req.probe_id != null || req.occupied_version != null ||
        req.departures != null || req.layout_generation != null) {
        if (req.live_cut_version !== 1 || intent.region_version !== 1 || !intent.population_seq || intent.is_dungeon)
            throw Error("Invalid live region heartbeat");
        intent.live_cut_version = 1;
        if (req.live_cut_id != null || req.live_cut_ack != null) {
            if (req.live_cut_ack !== "READY" && req.live_cut_ack !== "REJECT") throw Error("Invalid region acknowledgement");
            intent.live_cut_id = readId(req.live_cut_id);
            intent.live_cut_ack = req.live_cut_ack;
        }
        if (req.released_recoveries != null) {
            if (intent.live_cut_ack !== "READY" || !Number.isInteger(req.released_recoveries) ||
                req.released_recoveries < 1 || req.released_recoveries > 64) throw Error("Invalid recovery acknowledgement");
            intent.released_recoveries = req.released_recoveries;
        }
        if (req.occupied_version != null || req.departures != null || req.layout_generation != null) {
            if (req.occupied_version !== 1) throw Error("Invalid occupied region version");
            intent.occupied_version = 1;
            intent.layout_generation = req.layout_generation === "0" ? "0" : readRevision(req.layout_generation);
            if (req.departures != null) {
                if (intent.live_cut_ack !== "READY" || !intent.released_recoveries || !Array.isArray(req.departures) ||
                    req.departures.length < 1 || req.departures.length > Math.min(16, intent.released_recoveries))
                    throw Error("Invalid occupied region release");
                intent.departures = req.departures.map(function (actor) {
                    var p = actor && actor.position;
                    if (!p || ![p.x,p.y,p.z].every(function(v) { return Number.isFinite(v) && Math.abs(v) <= 2147483648; }) ||
                        !Number.isFinite(p.yaw) || Math.abs(p.yaw) > 180) throw Error("Invalid occupied region position");
                    return {id:readId(actor.id),epoch:readRevision(actor.epoch),position:{x:p.x,y:p.y,z:p.z,yaw:p.yaw}};
                });
            }
        }
        if (req.probe_id != null) {
            if (intent.live_cut_id || typeof req.probe_clear !== "boolean" || !Number.isInteger(req.probe_p95_us)
                || req.probe_p95_us < 1 || req.probe_p95_us > 60000000) throw Error("Invalid region pressure sample");
            intent.probe_id = readId(req.probe_id);
            intent.probe_samples = readRevision(req.probe_samples);
            intent.probe_p95_us = req.probe_p95_us;
            intent.probe_clear = req.probe_clear;
        }
    }
    return runCommand(nk, "SELECT pj_region_heartbeat($1::jsonb)::text AS result", [JSON.stringify(intent)]);
}

function rpcWorldRegionBoundary(ctx, logger, nk, payload) {
    return submitRegionFrame(ctx, nk, payload, false);
}

function rpcWorldRegionEngagement(ctx, logger, nk, payload) {
    return submitRegionFrame(ctx, nk, payload, true);
}

function submitRegionFrame(ctx, nk, payload, engagement) {
    var r = readServerRequest(ctx, nk, payload);
    if (!ctx.env || ctx.env.PROJECT_J_REGION_BOUNDARY !== "1") return JSON.stringify({status:"DISABLED"});
    if (engagement && ctx.env.PROJECT_J_REGION_ENGAGEMENT !== "1") return JSON.stringify({status:"DISABLED"});
    if (!Array.isArray(r.actors) || r.actors.length > 96 || typeof r.complete !== "boolean")
        throw Error("Invalid region frame");
    var intent = {zone:readWorldZone(r.zone),channel:readWorldChannel(r.channel),worker:readId(r.worker),
        seq:readRevision(r.seq),generation:r.generation === "0" ? "0" : readRevision(r.generation),
        complete:r.complete,actors:[]};
    r.actors.forEach(function (p) {
        if (!p || !Number.isInteger(p.flags) || p.flags < 0 || p.flags > 3 ||
            ![p.x,p.y,p.z].every(function(v) { return Number.isFinite(v) && Math.abs(v) <= 1000000000; }))
            throw Error("Invalid region sample");
        var sample = {x:p.x,y:p.y,z:p.z,flags:p.flags};
        if ((p.flags & 1) === 0) {
            sample.id = readId(p.id);
            sample.epoch = readRevision(p.epoch);
        }
        intent.actors.push(sample);
    });
    if (engagement) {
        if (typeof r.pvp !== "boolean") throw Error("Invalid engagement policy");
        intent.pvp = r.pvp;
        return runCommand(nk, "SELECT pj_region_engagement($1::jsonb)::text AS result", [JSON.stringify(intent)]);
    }
    return runCommand(nk, r.combat_version === 1
        ? "SELECT pj_region_boundary_combat($1::jsonb)::text AS result"
        : "SELECT pj_region_boundary($1::jsonb)::text AS result", [JSON.stringify(intent)]);
}

function rpcWorldRegionApproach(ctx, logger, nk, payload) {
    var r = readServerRequest(ctx, nk, payload);
    if (!ctx.env || ctx.env.PROJECT_J_REGION_APPROACH !== "1") return JSON.stringify({status:"DISABLED"});
    if ((r.axis !== "x" && r.axis !== "y") || (r.direction !== 1 && r.direction !== -1) ||
        !r.position || ![r.position.x, r.position.y, r.position.z].every(function(v) {
            return Number.isFinite(v) && Math.abs(v) <= 1000000000;
        })) throw Error("Invalid region approach");
    var intent = {zone:readWorldZone(r.zone), channel:readWorldChannel(r.channel), worker:readId(r.worker),
        character_id:readId(r.character_id), session_epoch:readRevision(r.session_epoch),
        generation:r.generation === "0" ? "0" : readRevision(r.generation), axis:r.axis, direction:r.direction,
        position:{x:r.position.x,y:r.position.y,z:r.position.z,yaw:0}};
    return runCommand(nk, "SELECT pj_region_approach($1::jsonb)::text AS result", [JSON.stringify(intent)]);
}

function rpcWorldRegionTransfer(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var intent = { character_id: readId(req.character_id), session_epoch: readRevision(req.session_epoch),
        zone: readWorldZone(req.zone), channel: readWorldChannel(req.channel), worker: readId(req.worker), action: req.action };
    if (req.action === "cancel") {
        intent.transfer_id = readId(req.transfer_id);
    } else if (req.action === "prepare" || req.action === "checkpoint") {
        if (req.action === "checkpoint") intent.checkpoint_seq = readRevision(req.checkpoint_seq);
        var p = req.position;
        if (!p || !Number.isFinite(p.x) || !Number.isFinite(p.y) || !Number.isFinite(p.z) || !Number.isFinite(p.yaw)
            || Math.abs(p.x) > 2147483648 || Math.abs(p.y) > 2147483648 || Math.abs(p.z) > 2147483648 || Math.abs(p.yaw) > 180)
            throw Error("Invalid region position");
        intent.position = {x:p.x, y:p.y, z:p.z, yaw:p.yaw};
    } else throw Error("Unknown region operation");
    var coordinated = req.action === "prepare" && ctx.env && ctx.env.PROJECT_J_REGION_BOUNDARY === "1";
    return runCommand(nk, coordinated
        ? "SELECT pj_region_transfer_coordinated($1::uuid,$2::jsonb)::text AS result"
        : "SELECT pj_region_transfer($1::uuid,$2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function rpcWorldChannelList(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    return runCommand(nk, "SELECT pj_world_channel_list($1)::text AS result", [readWorldZone(req.zone)]);
}

function rpcWorldInventory(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    return runCommand(nk, "SELECT pj_online_inventory($1::uuid, $2::bigint)::text AS result",
        [readId(req.character_id), readRevision(req.session_epoch)]);
}

function rpcWorldBagEdit(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (["use", "split", "merge", "swap"].indexOf(req.edit) < 0) throw Error("Invalid bag command");
    var intent = { character_id: readId(req.character_id), session_epoch: readRevision(req.session_epoch),
        edit: req.edit, source: readId(req.source) };
    if (req.target != null) intent.target = readId(req.target);
    ["source_count", "target_count", "source_order", "target_order", "amount", "max_stack"].forEach(function (field) {
        if (!Number.isInteger(req[field]) || req[field] < -1 || req[field] > 2147483647) throw Error("Invalid bag count or order");
        intent[field] = req[field];
    });
    return runCommand(nk, "SELECT pj_online_bag_edit($1::uuid, $2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function rpcDungeonStatus(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    return runCommand(nk, "SELECT (pj_dungeon_status($1::uuid) || COALESCE((" +
        "SELECT jsonb_build_object('zone', c.zone_id, 'channel', c.channel_id) " +
        "FROM pj_dungeon_instances i JOIN pj_world_channels c ON c.incarnation = i.worker_incarnation AND c.endpoint = i.server_endpoint " +
        "WHERE i.instance_id = $1::uuid AND c.is_dungeon AND NOT c.draining AND c.leased_until > clock_timestamp() LIMIT 1" +
        "), '{}'::jsonb))::text AS result", [readId(req.instance_id)]);
}

function rpcWorldEquipmentEdit(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (!Number.isInteger(req.slot) || req.slot < 1 || req.slot > 9 || typeof req.equip !== "boolean"
        || typeof req.definition !== "string" || req.definition.length < 1 || req.definition.length > 128
        || !Number.isInteger(req.version) || req.version < 1 || req.version > 2147483647) throw Error("Invalid equipment command");
    var intent = { character_id: readId(req.character_id), session_epoch: readRevision(req.session_epoch),
        item: readId(req.item), slot: req.slot, equip: req.equip, definition: req.definition, version: req.version };
    if (req.expected_slot_item != null) intent.expected_slot_item = readId(req.expected_slot_item);
    return runCommand(nk, "SELECT pj_online_equipment_edit($1::uuid, $2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function rpcWorldCraftCommit(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (["craft", "start", "collect", "cancel", "gather"].indexOf(req.kind) < 0
        || !Array.isArray(req.changes) || req.changes.length > 256) throw Error("Invalid craft command");
    var intent = { character_id: readId(req.character_id), session_epoch: readRevision(req.session_epoch),
        expected_revision: readRevision(req.expected_revision), kind: req.kind, changes: req.changes };
    if (req.kind === "start" || req.kind === "craft") {
        if (typeof req.recipe !== "string" || req.recipe.length < 1 || req.recipe.length > 64
            || !Number.isInteger(req.recipe_version) || req.recipe_version < 1 || req.recipe_version > 2147483647
            || !Number.isInteger(req.batches) || req.batches < 1 || req.batches > 100
            || typeof req.rules !== "string" || !/^[a-f0-9]{40}$/i.test(req.rules)) throw Error("Invalid recipe");
        intent.recipe = req.recipe;
        intent.recipe_version = req.recipe_version;
        intent.batches = req.batches;
        intent.rules = req.rules;
    }
    if (req.kind === "gather") {
        if (typeof req.gather_item !== "string" || req.gather_item.length < 1 || req.gather_item.length > 64
            || !Number.isInteger(req.gather_version) || req.gather_version < 1 || req.gather_version > 2147483647
            || !Number.isInteger(req.gather_count) || req.gather_count < 1 || req.gather_count > 1000000
            || (req.gather_event != null && (typeof req.gather_event !== "string" || req.gather_event.length > 64)))
            throw Error("Invalid gather reward");
        intent.gather_item = req.gather_item;
        intent.gather_version = req.gather_version;
        intent.gather_count = req.gather_count;
        if (req.gather_event != null) intent.gather_event = req.gather_event;
    } else if (req.kind !== "craft") intent.job_id = readId(req.job_id);
    if (req.kind === "start") intent.job_terms = req.job_terms;
    return runCommand(nk, "SELECT pj_online_craft_commit($1::uuid, $2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function rpcWorldQuestEdit(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (["accept", "track", "progress", "claim"].indexOf(req.kind) < 0 || (req.kind !== "progress"
        && (typeof req.quest !== "string" || req.quest.length < 1 || req.quest.length > 64))) throw Error("Invalid quest edit");
    var intent = { character_id: readId(req.character_id), session_epoch: readRevision(req.session_epoch),
        kind: req.kind, quest: req.quest };
    if (req.kind === "accept") intent.row = req.row;
    else if (req.kind === "track") intent.tracked = req.tracked;
    else if (req.kind === "claim") {
        if (!Number.isInteger(req.definition_version) || req.definition_version < 1 || req.definition_version > 2147483647
            || !Number.isInteger(req.reward_level) || req.reward_level < 1 || req.reward_level > 10000
            || !Array.isArray(req.reward_items) || req.reward_items.length > 8) throw Error("Invalid quest reward");
        intent.definition_version = req.definition_version;
        intent.expected_profile_revision = readRevision(req.expected_profile_revision);
        intent.reward_level = req.reward_level;
        intent.reward_xp = req.reward_xp === "0" ? "0" : readRevision(req.reward_xp);
        intent.reward_items = req.reward_items.map(function (reward) {
            if (!reward || typeof reward.definition !== "string" || reward.definition.length < 1 || reward.definition.length > 64
                || !Number.isInteger(reward.version) || reward.version < 1 || reward.version > 2147483647
                || !Number.isInteger(reward.level) || reward.level < 1 || reward.level > 10000
                || !Number.isInteger(reward.quantity) || reward.quantity < 1 || reward.quantity > 1000000
                || !Number.isInteger(reward.max_stack) || reward.max_stack < 1 || reward.max_stack > 2147483647)
                throw Error("Invalid quest reward item");
            return { definition: reward.definition, version: reward.version, level: reward.level,
                quantity: reward.quantity, max_stack: reward.max_stack };
        });
    }
    else intent.changes = req.changes;
    return runCommand(nk, "SELECT pj_online_quest_edit($1::uuid, $2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function rpcWorldAdvancement(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (typeof req.advancement !== "string" || req.advancement.length < 1 || req.advancement.length > 64
        || typeof req.class !== "string" || req.class.length < 1 || req.class.length > 64) throw Error("Invalid advancement");
    var intent = { character_id: readId(req.character_id), session_epoch: readRevision(req.session_epoch),
        expected_profile_revision: readRevision(req.expected_profile_revision), class: req.class, advancement: req.advancement };
    return runCommand(nk, "SELECT pj_online_advancement($1::uuid, $2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function rpcWorldQuestProgress(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (req.kind !== "progress") throw Error("Invalid earned quest progress");
    var intent = { character_id: readId(req.character_id), session_epoch: readRevision(req.session_epoch),
        kind: req.kind, earned_at: readRevision(req.earned_at), changes: req.changes };
    return runCommand(nk, "SELECT pj_online_earned_quest_progress($1::uuid, $2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function rpcWorldHunt(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var intent = {character_id: readId(req.character_id), session_epoch: readRevision(req.session_epoch),
        earned_at: readRevision(req.earned_at), xp: req.xp, cap: req.cap, requirements: req.requirements, changes: req.changes};
    return runCommand(nk, "SELECT pj_online_hunt($1::uuid,$2::jsonb)::text AS result",
        [readId(req.idempotency_key), JSON.stringify(intent)]);
}

function rpcWorldSetChatBlock(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (typeof req.block !== "boolean") throw Error("Invalid block state");
    return runCommand(nk, "SELECT pj_set_chat_block($1::uuid,$2::bigint,$3::bigint,$4::uuid,$5::boolean)::text AS result",
        [readId(req.character_id), readRevision(req.session_epoch), readRevision(req.block_revision), readId(req.target), req.block]);
}

function rpcWorldQuestHistory(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (!Number.isInteger(req.count) || req.count < 0 || req.count > 65536
        || !Number.isInteger(req.ordinal) || req.ordinal < 0 || req.ordinal >= 2048) throw Error("Invalid quest history page");
    return runCommand(nk, "SELECT pj_online_quest_history_page($1::uuid, $2::bigint, $3::integer, $4::integer)::text AS result",
        [readId(req.character_id), readRevision(req.session_epoch), req.count, req.ordinal]);
}

function rpcDungeonClear(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (req.quest_event != null && (typeof req.quest_event !== "string" || req.quest_event.length > 64))
        throw Error("Invalid dungeon quest event");
    return runCommand(nk, "SELECT pj_dungeon_clear($1::uuid, $2::uuid, $3::jsonb)::text AS result",
        [readId(req.worker_id), readId(req.instance_id), JSON.stringify({ rewards: req.rewards, quest_event: req.quest_event })]);
}

function rpcDungeonHeartbeat(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (typeof req.server_endpoint !== "string" || typeof req.dungeon_id !== "string") throw Error("Invalid worker registration");
    return runCommand(nk, "SELECT jsonb_build_object('ok', pj_dungeon_heartbeat($1::uuid, $2, $3))::text AS result",
        [readId(req.worker_id), req.server_endpoint, req.dungeon_id]);
}

function rpcDungeonWorkerAdmission(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    return runCommand(nk, "SELECT pj_dungeon_worker_admission($1::uuid)::text AS result", [readId(req.worker_id)]);
}

function rpcDungeonAcknowledge(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    return runCommand(nk, "SELECT pj_dungeon_acknowledge($1::uuid, $2::uuid)::text AS result",
        [readId(req.worker_id), readId(req.instance_id)]);
}

function rpcWorldChannelRoute(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (typeof req.zone !== "string" || req.zone.length < 1 || req.zone.length > 64) throw Error("Invalid zone");
    var preferred = Number.isInteger(req.preferred_channel) && req.preferred_channel >= 1 ? req.preferred_channel : 1;
    return runCommand(nk, "SELECT pj_route_or_enqueue_channel($1::uuid, $2::uuid, $3, $4)::text AS result",
        [readId(req.account_id), readId(req.character_id), req.zone, preferred]);
}

function rpcSecurityReportViolation(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    if (typeof req.violation_code !== "string" || req.violation_code.length < 1 || req.violation_code.length > 64
        || !Number.isInteger(req.severity) || req.severity < 1 || req.severity > 3) {
        throw Error("Invalid security violation report");
    }
    var zone = typeof req.zone === "string" && req.zone.length <= 64 ? req.zone : "";
    var details = req.details && typeof req.details === "object" ? req.details : {};
    return runCommand(nk, "SELECT pj_record_security_violation($1::uuid, $2, $3, $4, $5::jsonb)::text AS result",
        [readId(req.character_id), req.violation_code, req.severity, zone, JSON.stringify(details)]);
}

function rpcMaintenancePruneReceipts(ctx, logger, nk, payload) {
    var req = readServerRequest(ctx, nk, payload);
    var days = Number.isInteger(req.retention_days) && req.retention_days >= 7 ? req.retention_days : 7;
    var limit = Number.isInteger(req.batch_limit) && req.batch_limit >= 100 ? Math.min(req.batch_limit, 50000) : 10000;
    return runCommand(nk, "SELECT pj_prune_expired_receipts($1, $2)::text AS result", [days, limit]);
}
