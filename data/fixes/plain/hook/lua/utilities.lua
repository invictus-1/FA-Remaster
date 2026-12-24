-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): "enemy units"
-- were all units of any other army, so a stun with a radius (an EMP, the Chrono Dampener, a Cybran nuke) held the allies' too.
do
    local all = GetEnemyUnitsInSphere
    function GetEnemyUnitsInSphere(unit, position, radius)
        local found = all(unit, position, radius)
        if not found then return found end
        local army, others = unit:GetArmy(), {}
        for _, v in found do
            if not IsAlly(army, v:GetArmy()) then table.insert(others, v) end
        end
        return others
    end
end
