-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): headquarters' two
-- lines for a control centre that is taken by somebody else than the player were never spoken (their condition was always false).
do
    local taken = ControlCenterCaptured
    function ControlCenterCaptured(center, captor)
        if captor:GetArmy() ~= Player then
            ScenarioFramework.Dialogue(ScenarioInfo.ControlCenterPossession == Player and OpStrings.X06_M02_160 or OpStrings.X06_M02_200)
        end
        return taken(center, captor)
    end

    -- Thel-Uuthow's lines about his victims waited for the victims of Fletcher, who is dead by then, and two of his lines were
    -- Vendetta's; one line of Fletcher's stood there twice, so that the other was never heard.
    local fletcher, tau = SetupFletcherTauntTriggers, SetupTauTauntTriggers
    function SetupFletcherTauntTriggers()
        local add = FletcherTM.AddEnemiesKilledTaunt
        FletcherTM.AddEnemiesKilledTaunt = function(self, line, brain, category, number)
            return add(self, line == 'TAUNT48' and number == 1 and 'TAUNT49' or line, brain, category, number)
        end
        fletcher()
        FletcherTM.AddEnemiesKilledTaunt = add
    end
    function SetupTauTauntTriggers()
        local lost, killed = TauTM.AddUnitsKilledTaunt, TauTM.AddEnemiesKilledTaunt
        TauTM.AddUnitsKilledTaunt = function(self, line, ...)
            return lost(self, line == 'TAUNT8' and 'TAUNT16' or line, unpack(arg))
        end
        TauTM.AddEnemiesKilledTaunt = function(self, line, brain, category, number)
            return killed(self, line == 'TAUNT9' and 'TAUNT17' or line, ArmyBrains[Seraphim], category, number)
        end
        tau()
        TauTM.AddUnitsKilledTaunt, TauTM.AddEnemiesKilledTaunt = lost, killed
    end
end
