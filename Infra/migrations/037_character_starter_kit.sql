BEGIN;

-- Opt in only from the trusted character creator. Existing provisioners keep
-- their own INSERT path. No login hook, backfill or callable grant operation.
CREATE OR REPLACE FUNCTION pj_create_character_with_starter_kit(
    p_account UUID, p_character UUID, p_name TEXT, p_class TEXT
) RETURNS UUID
LANGUAGE plpgsql SECURITY INVOKER
SET search_path = pg_catalog, public, pg_temp AS $$
DECLARE
    nil CONSTANT UUID := '00000000-0000-0000-0000-000000000000';
    capacity INT;
    expected INT;
    inserted INT;
BEGIN
    IF coalesce(p_account, nil) = nil OR coalesce(p_character, nil) = nil
        OR coalesce(length(p_name), 0) NOT BETWEEN 1 AND 32 OR p_name !~ '[^[:space:]]'
        OR coalesce(length(p_class), 0) NOT BETWEEN 1 AND 64 THEN
        RAISE EXCEPTION 'Invalid character creation parameters' USING ERRCODE = '22023';
    END IF;

    -- Hold the active-account decision through commit, including when the
    -- caller created the account earlier in this same provisioning transaction.
    PERFORM 1 FROM pj_accounts WHERE account_id = p_account AND status = 'ACTIVE' FOR SHARE;
    IF NOT FOUND THEN
        RAISE EXCEPTION 'An active account is required' USING ERRCODE = '22023';
    END IF;

    -- The unique character INSERT is the grant boundary. A competing creator,
    -- lost response or name collision must never touch an existing inventory.
    INSERT INTO pj_characters(character_id, account_id, char_name, class_id)
    VALUES (p_character, p_account, p_name, p_class)
    ON CONFLICT DO NOTHING RETURNING inventory_capacity INTO capacity;
    IF NOT FOUND THEN
        RAISE EXCEPTION 'Character ID or name already exists' USING ERRCODE = '23505';
    END IF;

    -- Add future class kits here. Slot numbers follow EProject_JEquipmentSlot.
    -- Equipped items still occupy one bag row each. NULL means a bag-only
    -- alternative, ordered after worn items without claiming a second slot.
    WITH kits(class_id, equip_slot, item_id, schema_version) AS (VALUES
        ('Spellblade', 1,    'Spellblade.Starter',            1),
        ('Spellblade', 3,    'Spellblade.Calista.Chest',      1),
        ('Spellblade', 4,    'Spellblade.Calista.Hands',      1),
        ('Spellblade', 5,    'Spellblade.Calista.Legs',       1),
        ('Spellblade', 6,    'Spellblade.Calista.Feet',       1),
        ('Spellblade', 8,    'Spellblade.Calista.Back',       1),
        ('Spellblade', NULL, 'Spellblade.Calista.HalfMantle', 1)
    ), selected AS (
        SELECT equip_slot, item_id, schema_version,
            (row_number() OVER (ORDER BY equip_slot NULLS LAST, item_id COLLATE "C", schema_version) - 1)::INT AS bag_slot
        FROM kits WHERE class_id = p_class
    ), granted AS (
        INSERT INTO pj_inventory_items(item_instance_id, owner_character_id, owner_scope,
            definition_id, definition_version, quantity, slot_index, equipped_slot)
        SELECT gen_random_uuid(), p_character, 'CHAR_INV', item_id, schema_version, 1, bag_slot, equip_slot
        FROM selected
        RETURNING item_instance_id
    )
    SELECT (SELECT count(*) FROM selected), (SELECT count(*) FROM granted) INTO expected, inserted;
    IF expected = 0 THEN
        RAISE EXCEPTION 'No starter kit for this class' USING ERRCODE = '22023';
    END IF;
    IF expected > capacity OR inserted <> expected THEN
        RAISE EXCEPTION 'Incomplete starter inventory' USING ERRCODE = '23514';
    END IF;
    -- Inventory revision 1 describes the complete initial snapshot. There is
    -- no live session or subsequent equipment edit during character creation.
    RETURN p_character;
END;
$$;
REVOKE EXECUTE ON FUNCTION pj_create_character_with_starter_kit(UUID, UUID, TEXT, TEXT) FROM PUBLIC;

INSERT INTO pj_schema_migrations(version, description)
VALUES (37, 'Opt-in character creation with an atomic, server-defined equipment kit')
ON CONFLICT (version) DO NOTHING;
COMMIT;
