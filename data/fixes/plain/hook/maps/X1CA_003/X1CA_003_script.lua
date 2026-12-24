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

    -- The six were counted together only when one was finished: was the last of them lost, the finished ones stood there for good.
    local start = StartMission2
    function StartMission2()
        start()
        ScenarioInfo.M2P1:AddProgressCallback(function()
            ForkThread(function()
                WaitTicks(2)        -- (what counts the lost ones comes first)
                if ScenarioInfo.M2P1.Active and not ScenarioInfo.M2Ending and NumBombers > 0 and NumBombers + ScenarioInfo.NumBombersDestroyed == 6 then
                    NumBombers = NumBombers - 1
                    finished()
                end
            end)
        end)
    end
end

-- The saboteurs' stun is meant for the Seraphim ("will stun Seraphim units"); it held everybody's units there, the player's too.
do
    function PriestReward(location)
        ScenarioInfo.M2RewardUsed = true
        ScenarioInfo.M2PriestRewardPing:Destroy()
        local radius, held = 15, {}
        ScenarioFramework.CreateVisibleAreaLocation(radius, location, 30, ArmyBrains[Player])
        for _, unit in ArmyBrains[Seraphim]:GetUnitsAroundPoint(categories.ALLUNITS, location, radius) or {} do
            if IsEnemy(Player, unit:GetArmy()) then
                unit:SetAllWeaponsEnabled(false)
                table.insert(held, unit)
            end
        end
        ForkThread(function()
            WaitSeconds(30)
            for _, unit in held do
                if not unit:IsDead() then unit:SetAllWeaponsEnabled(true) end
            end
        end)
    end
end
