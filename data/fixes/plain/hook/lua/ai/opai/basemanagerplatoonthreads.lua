-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): engineers sent to a
-- new base of the enemy's in a mission are taken off the old one's count with a mark, and the mark stayed: at the new base their
-- death was not counted, so that nobody was sent after them.
do
    local split = BaseManagerEngineerPlatoonSplit
    function BaseManagerEngineerPlatoonSplit(platoon)
        local marked = {}
        for _, unit in platoon:GetPlatoonUnits() do
            if unit.Subtracted and not unit:IsDead() then
                table.insert(marked, { unit, unit.BaseName })
                unit.Subtracted, unit.BaseName = nil, nil
            end
        end
        split(platoon)
        for _, one in marked do
            if not one[1].BaseName then     -- (no place for it at the new base: it stays as it was)
                one[1].Subtracted, one[1].BaseName = true, one[2]
            end
        end
    end
end

-- The engineer that finishes what another one left half built (/lua/editor/basemanagerbuildconditions.lua): it was never sent, and would
-- not have come back, for the work it had done was not taken off the list.
do
    function BuildUnfinishedStructures(platoon)
        platoon:Stop()
        local aiBrain, eng = platoon:GetBrain(), platoon:GetPlatoonUnits()[1]
        if not eng or eng:IsDead() then
            aiBrain:DisbandPlatoon(platoon)
            return
        end
        local name = platoon.PlatoonData.BaseName
        local base = aiBrain.BaseManagers[name]
        local named = ScenarioInfo.UnitNames[aiBrain:GetArmyIndex()] or {}
        for building, open in base.UnfinishedBuildings do
            local unit = open and named[building]
            if unit and not unit:IsDead() and unit:GetFractionComplete() < 1 then
                local alone = true
                for _, other in aiBrain:GetListOfUnits(categories.ENGINEER, false) do
                    if other ~= eng and other:GetUnitBeingBuilt() == unit then alone = false end
                end
                if alone then
                    local done = unit:GetFractionComplete()
                    IssueClearCommands({ eng })
                    IssueRepair({ eng }, unit)
                    repeat
                        WaitSeconds(3)
                        if not aiBrain:PlatoonExists(platoon) then return end
                    until eng:IsIdleState()
                    -- (finished, gone, or out of its reach)
                    if not unit:IsDead() and unit:GetFractionComplete() >= 1 then base:DecrementUnitBuildCounter(building) end
                    if unit:IsDead() or unit:GetFractionComplete() >= 1 or unit:GetFractionComplete() <= done then base.UnfinishedBuildings[building] = false end
                    return      -- (the engineer's own loop asks again)
                end
            end
        end
        WaitSeconds(1)
    end
end
