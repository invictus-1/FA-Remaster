-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the bombers meant for the
-- Princess were counted wrong. One that died with its builder counted twice, one that was shot down once it was finished counted
-- as finished and as dead: the attack came too early, or (the sum stepped over the six) never.
do
    function M2ExperimentalEngineerDeath(unit)
        local bomber = unit:GetUnitBeingBuilt()
        if bomber and not bomber:IsDead() then bomber:Kill() end
    end

    local finished = M2ExperimentalFinishBuild
    function M2ExperimentalFinishBuild(unit)
        ScenarioFramework.CreateUnitDestroyedTrigger(function()
            if not ScenarioInfo.M2Ending then NumBombers = NumBombers - 1 end     -- (the film of the attack shows as many)
        end, unit)
        return finished(unit)
    end
end
