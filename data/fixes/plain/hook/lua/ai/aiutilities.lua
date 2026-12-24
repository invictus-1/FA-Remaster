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
