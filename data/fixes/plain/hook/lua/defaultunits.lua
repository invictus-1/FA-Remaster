-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a factory
-- that is lost takes the unit it has on its slip with it, but it keeps the name of the last one it finished: that unit
-- vanished too, minutes later and wherever it was. A finished unit is not shown to it.
do
    local killed = FactoryUnit.OnKilled
    local function OnKilled(self, instigator, type, overkillRatio)
        local made = self.UnitBeingBuilt
        if made and (made:BeenDestroyed() or made:GetFractionComplete() >= 1) then
            self.UnitBeingBuilt = nil
        else
            made = nil
        end
        killed(self, instigator, type, overkillRatio)
        if made then self.UnitBeingBuilt = made end      -- (its thread may still ask how far it has rolled off)
    end
    -- a class holds copies of its bases' functions, and so does each of its states: all those made above of the factory's
    local seen = {}
    local function Give(class)
        if seen[class] then return end
        seen[class] = true
        if rawget(class, 'OnKilled') == killed then class.OnKilled = OnKilled end
        local spec = rawget(class, '__spec')
        if spec and rawget(spec, 'OnKilled') == killed then spec.OnKilled = OnKilled end
        for _, v in class do
            if type(v) == 'table' and getmetatable(v) == State then Give(v) end
        end
    end
    for _, v in getfenv(1) do
        if type(v) == 'table' and getmetatable(v) == Class then Give(v) end
    end
end
