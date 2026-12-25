-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- A mission's replay is the mission that was played. The missions' scripts ask in the simulation for the army in focus and
-- mean the player's (whose units the enemy hunts, whose sight shows a target, the enemy's build conditions); in a replay
-- nobody is in focus, or whomever the viewer looks at, and the mission went another way from its first second. There they
-- get the army that was played, whatever the viewer looks at. Skirmishes have several players and do not ask: as before.
if SessionIsReplay() then
    local inFocus, played = GetFocusArmy, nil
    function GetFocusArmy()
        if played == nil and ScenarioInfo.ArmySetup then
            played = false
            if ScenarioInfo.type == 'campaign' then
                for name, army in ScenarioInfo.ArmySetup do
                    if army.Human then played = army.ArmyIndex end
                end
            end
        end
        return played or inFocus()
    end
end
