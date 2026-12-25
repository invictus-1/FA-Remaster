-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- list of buildings whose engineer died before they were finished goes by their names; it was asked for its length, which is always
-- 0 then, and so the enemy's bases in the missions left them standing half built.
do
    function UnfinishedBuildingsCheck(aiBrain, baseName)
        local base = aiBrain.BaseManagers[baseName]
        if not base then return false end
        local named, busy
        for name, open in base.UnfinishedBuildings do
            if open then
                named = named or ScenarioInfo.UnitNames[base.AIBrain:GetArmyIndex()] or {}
                local unit = named[name]
                if unit and not unit:IsDead() and unit:GetFractionComplete() < 1 then
                    if not busy then
                        busy = {}
                        for _, eng in base.AIBrain:GetListOfUnits(categories.ENGINEER, false) do
                            local made = eng:GetUnitBeingBuilt()
                            if made and made.UnitName then busy[made.UnitName] = true end
                        end
                    end
                    if not busy[name] then return true end
                end
            end
        end
        return false
    end
end
