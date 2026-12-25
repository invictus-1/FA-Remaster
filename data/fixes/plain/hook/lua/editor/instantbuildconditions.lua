-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a commander that has not been
-- through this list of upgrades yet, but through the one before it (ai/aibuilders/aieconomicbuilders.lua). It stands in this file because the
-- game asks only the conditions of a few files anew each time; an answer some seconds old would hand out a list just finished once more.
function CommanderWants(aiBrain, list, before)
    local wants = false
    for _, unit in aiBrain:GetListOfUnits(categories.COMMAND, false) or {} do
        if not unit:IsDead() then
            local done = unit.UpgradesDone or {}
            if done[list] or before and not done[before] or (unit.UpgradeRest or 0) > GetGameTimeSeconds() then return false end
            wants = true
        end
    end
    return wants
end
