-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): no computer player's list held
-- the job of the Aeon's great resource building (the Paragon), though the game has it ready with its conditions. The main bases that build
-- experimentals have it now.
do
    local old = AddGlobalBaseTemplate
    function AddGlobalBaseTemplate(aiBrain, locationType, baseBuilderName)
        old(aiBrain, locationType, baseBuilderName)
        local base = BaseBuilderTemplates[baseBuilderName]
        if locationType ~= 'MAIN' or not base then return end
        local has = false
        for _, name in base.Builders do
            if name == 'EconomicExperimentalEngineers' then return end
            if string.find(name, 'ExperimentalEngineers$') then has = true end
        end
        if has then AddGlobalBuilderGroup(aiBrain, locationType, 'EconomicExperimentalEngineers') end
    end
end
