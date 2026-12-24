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
end
