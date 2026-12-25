
-- BlackOps Unleashed fix (FA Remastered): when the Tempest dies on the water, the mod's script starts two threads by the names
-- ExplosionThread and SinkThread, which FAF's units no longer have. The script broke off there, before the unit's own death: the ship
-- stayed afloat, dead, for good. FAF's death does the sinking and its explosions by itself, so these two have nothing left to do.
do
    local Before = TypeClass or UAS0401
    UAS0401 = Class(Before) {
        ExplosionThread = Before.ExplosionThread or function(self) end,
        SinkThread = Before.SinkThread or function(self) end,
    }
    TypeClass = UAS0401
end
