-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): Fletcher asked a Cybran or an
-- Aeon player for help only once the fort had lost 95 % of its health (a UEF player: 1 %); and headquarters' line about the
-- fallen experimentals counted the enemy's commander as one of them.
do
    local setup = SetupFletcherTauntTriggers
    function SetupFletcherTauntTriggers()
        local add = FletcherTM.AddDamageTaunt
        FletcherTM.AddDamageTaunt = function(self, line, unit, lost)
            return add(self, line, unit, lost == .95 and .05 or lost)
        end
        setup()
        FletcherTM.AddDamageTaunt = add
    end

    function M4IncarnasDeadDialogue(unit)
        if unit == ScenarioInfo.SeraphimCDR then return end
        ScenarioInfo.M4IncarnasDead = ScenarioInfo.M4IncarnasDead + 1
        if ScenarioInfo.M4IncarnasDead == (Difficulty == 3 and 2 or 1) then
            ScenarioFramework.Dialogue(OpStrings.X01_M03_292, nil, nil, ScenarioInfo.SeraphimCDR)
        end
    end
end
