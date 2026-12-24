
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the camera flight to
-- a dead commander ended with an error when nothing of him was left, and the mission with it: what comes after it was never done.
do
    local fly = CDRDeathNISCamera
    function CDRDeathNISCamera(unit, hold)
        if not unit or unit:BeenDestroyed() then return end
        return fly(unit, hold)
    end
end
