-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a computer
-- player's engineer that is in no platoon and has no way to its place asked for transports for the platoon it has not: an
-- error, which ended its builder's thread. It says "no way" now, as it does when no transport comes.
do
    local move = EngineerMoveWithSafePath
    function EngineerMoveWithSafePath(aiBrain, unit, destination)
        if destination and not unit.PlatoonHandle and not unit:CanPathTo(destination) then
            return false
        end
        return move(aiBrain, unit, destination)
    end
end

-- Of several builders every helper went to the last in the list: the number of helpers a builder has was compared with a table. The
-- one with the fewest is put last.
do
    local assistees = GetAssistees
    function GetAssistees(aiBrain, location, kind, building, category)
        local list = assistees(aiBrain, location, kind, building, category)
        local n, best, fewest = table.getn(list or {})
        for i = 1, n do
            local helpers = table.getn(list[i]:GetGuards())
            if not best or helpers < fewest then best, fewest = i, helpers end
        end
        if not best or best == n then return list end
        local sorted = {}
        for i = 1, n do
            if i ~= best then table.insert(sorted, list[i]) end
        end
        table.insert(sorted, list[best])
        return sorted
    end
end
