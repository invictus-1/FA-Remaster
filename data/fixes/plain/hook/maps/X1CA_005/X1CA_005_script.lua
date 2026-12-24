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
end
