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
    -- An extractor whose upgrade is taken back got its blueprint's income: what the storages beside it add was gone for good.
    local stopped = MassCollectionUnit.OnStopBuild
    local function OnStopBuild(self, unitbuilding, order)
        stopped(self, unitbuilding, order)
        if self.MassProdAdjMod and not self:BeenDestroyed() and not self:IsDead() then self:UpdateProductionValues() end
    end
    -- An aircraft shot down keeps falling for a while: its shield fell with it, still up, and its radar still saw.
    local shot = AirUnit.OnKilled
    local function Falls(self, instigator, type, overkillRatio)
        shot(self, instigator, type, overkillRatio)
        if not self.DeathBounce and not self:BeenDestroyed() then
            if self.MyShield then self:DisableShield() end
            self:DisableUnitIntel()
        end
    end
    -- a class holds copies of its bases' functions, and so does each of its states: all those made above of these two
    local function Give(class, name, old, new, seen)
        if seen[class] then return end
        seen[class] = true
        if rawget(class, name) == old then class[name] = new end
        local spec = rawget(class, '__spec')
        if spec and rawget(spec, name) == old then spec[name] = new end
        for _, v in class do
            if type(v) == 'table' and getmetatable(v) == State then Give(v, name, old, new, seen) end
        end
    end
    local one, two, three = {}, {}, {}
    for _, v in getfenv(1) do
        if type(v) == 'table' and getmetatable(v) == Class then
            Give(v, 'OnKilled', killed, OnKilled, one)
            Give(v, 'OnStopBuild', stopped, OnStopBuild, two)
            Give(v, 'OnKilled', shot, Falls, three)
        end
    end
end
