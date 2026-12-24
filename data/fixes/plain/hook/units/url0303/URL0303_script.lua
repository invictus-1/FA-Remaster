-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): an
-- unfinished Loyalist stunned the units round it when it was shot, as a finished one does.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        OnKilled = function(self, instigator, type, overkillRatio)
            if self.UnitComplete then return Before.OnKilled(self, instigator, type, overkillRatio) end
            return CWalkingLandUnit.OnKilled(self, instigator, type, overkillRatio)
        end,
    }
    URL0303 = TypeClass
end
