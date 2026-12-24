-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): lines nobody ever
-- heard, for their conditions could not come true or named another objective, and the Czar's flight.
function M2PingReminder()
    if ScenarioInfo.M2AttackPing and not ScenarioInfo.M2PingUsed and ScenarioInfo.MissionNumber ~= 4 then
        ScenarioFramework.Dialogue(OpStrings.X02_M02_051)
    end
end

function M1P2Reminder1()
    if ScenarioInfo.M1P2.Active then
        ScenarioFramework.Dialogue(OpStrings.X02_M01_048)
        ScenarioFramework.CreateTimerTrigger(M1P2Reminder2, 2000)
    end
end

function M1P2Reminder2()
    if ScenarioInfo.M1P2.Active then
        ScenarioFramework.Dialogue(OpStrings.X02_M01_049)
    end
end

-- A second ping during the flight ended the first one's order: its thread took that for the arrival and unloaded on the way. Only
-- the newest ping's thread unloads now.
function MoveCzar(location)
    local flight = (ScenarioInfo.CzarFlight or 0) + 1
    ScenarioInfo.CzarFlight = flight
    ScenarioInfo.CzarLocation = location
    ForkThread(function()
        local czar = ScenarioInfo.M4Czar
        IssueStop({czar})
        IssueClearCommands({czar})
        local order = IssueMove({czar}, location)
        if flight == 1 then ScenarioFramework.CreateUnitDamagedTrigger(CzarDamaged, czar) end
        while not IsCommandDone(order) do WaitSeconds(.5) end
        if ScenarioInfo.CzarFlight == flight and not czar:IsDead() then
            IssueStop({czar})
            IssueClearCommands({czar})
            IssueTransportUnload({czar}, czar:GetPosition())
        end
    end)
end
