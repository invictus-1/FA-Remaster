-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- Seraphim commander's field heals by a share of a unit's health. That took the place of the unit's own repair, so one that
-- repairs itself faster was made slower by it (a support commander: 252 a second alone, 71 in the field).
do
    local before = BuffAffectUnit
    function BuffAffectUnit(unit, buffName, instigator, afterRemove)
        before(unit, buffName, instigator, afterRemove)
        if not afterRemove and Buffs[buffName].Affects.RegenPercent then
            local own = BuffCalculate(unit, nil, 'Regen', unit:GetBlueprint().Defense.RegenRate or 0)
            local field = BuffCalculate(unit, buffName, 'RegenPercent', unit:GetMaxHealth())
            if own > field then unit:SetRegenRate(own) end
        end
    end
end
