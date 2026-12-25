-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): no computer player's list held
-- the job of the Aeon's great resource building (the Paragon), though the game has it ready with its conditions. The main bases that build
-- experimentals have it now. It takes an engineer with five helpers half an hour, at 140 mass and 4,200 energy a second: more than many of these
-- players earn, and with their whole income in it they lost their armies and then the building. So they begin it with a good income only.
do
    local old, asked = AddGlobalBaseTemplate, false
    function AddGlobalBaseTemplate(aiBrain, locationType, baseBuilderName)
        old(aiBrain, locationType, baseBuilderName)
        local base = BaseBuilderTemplates[baseBuilderName]
        if locationType ~= 'MAIN' or not base then return end
        local has = false
        for _, name in base.Builders do
            if name == 'EconomicExperimentalEngineers' then return end
            if string.find(name, 'ExperimentalEngineers$') then has = true end
        end
        if not has then return end
        local job = Builders['Econ Exper Engineer']
        if job and not asked then  -- (in tenths of a second, as the game's own artillery asks)
            table.insert(job.BuilderConditions, { '/lua/editor/EconomyBuildConditions.lua', 'GreaterThanEconIncome', { 25, 500 } })
        end
        asked = true
        AddGlobalBuilderGroup(aiBrain, locationType, 'EconomicExperimentalEngineers')
    end
end
