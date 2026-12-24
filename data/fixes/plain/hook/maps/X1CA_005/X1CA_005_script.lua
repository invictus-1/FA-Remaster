-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): Amalia's two reminders of the
-- science facility were set for after the time in which it can be captured (1600 s against 1200 s).
do
    local start = StartMission3
    function StartMission3()
        start()
        if ScenarioInfo.M3S1 then ScenarioFramework.CreateTimerTrigger(M3S1Reminder1, 500) end
    end

    function M3S1Reminder1()
        if ScenarioInfo.M3S1.Active then
            -- (she is the speaker: silent once she is dead)
            ScenarioFramework.Dialogue(OpStrings.X05_M03_300, nil, nil, ScenarioInfo.Amalia)
            ScenarioFramework.CreateTimerTrigger(M3S1Reminder2, 350)
        end
    end

    function M3S1Reminder2()
        if ScenarioInfo.M3S1.Active then
            ScenarioFramework.Dialogue(OpStrings.X05_M03_310, nil, nil, ScenarioInfo.Amalia)
        end
    end

    -- The second wave of siege bots asked for a setting that does not exist (a letter in its name) and always came.
    ScenarioInfo.Options.Diffculty = Difficulty

    -- QAI's Czar stopped for good at the first hit, and so did the aircraft it let out: both go on to attack.
    local damaged = CzarDamaged
    function CzarDamaged()
        if ScenarioInfo.BombersReleased then return end
        damaged()
        ForkThread(function()
            WaitSeconds(15)     -- (as many aircraft as it can hold are out by then)
            local chain, czar = 'M3_QAI_AirBase_Attack_1_Chain', ScenarioInfo.M3Czar
            if not czar:IsDead() then
                IssueClearCommands({czar})
                ScenarioFramework.GroupPatrolChain({czar}, chain)
            end
            local out = {}
            for _, unit in ScenarioInfo.M3CzarPassengers do
                if not unit:IsDead() and not unit:IsUnitState('Attached') then table.insert(out, unit) end
            end
            if table.getn(out) > 0 then
                IssueClearCommands(out)
                ScenarioFramework.GroupPatrolChain(out, chain)
            end
        end)
    end
end
