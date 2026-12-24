-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): an
-- Aeon computer player's Tempest that found many buildings near stopped for good (a number its choice of what to build reads was
-- never counted: an error ended its thread), and the ships it built never made room, nor were the lost ones replaced.
do
    numLand = 0     -- (what the choice compares the buildings with: any number of them is enough)
    local out = TempestBuiltUnitMoveOut
    function TempestBuiltUnitMoveOut(unit, position, heading)       -- (it was called without the platoon, its second value)
        local platoon = unit.PlatoonHandle
        for _, one in platoon and platoon:GetPlatoonUnits() or {} do
            if EntityCategoryContains(categories.uas0401, one) then unit.Tempest = one end
        end
        out(unit, platoon or {}, position, heading)
    end
    function TempestUnitDeath(unit)
        local ship = unit.Tempest
        if ship and not ship:IsDead() and ship.BuiltUnitCount then ship.BuiltUnitCount = ship.BuiltUnitCount - 1 end
    end
end
