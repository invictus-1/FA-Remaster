
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): one that
-- was hardly begun went up with the blast of a finished one. The other experimentals' blasts ask first whether it is finished. It left its
-- lightning storm behind as well.
do
    local finished = TypeClass.DeathThread
    TypeClass.DeathThread = function(self, overkillRatio, instigator)
        if self:GetFractionComplete() < 1 then
            return SWalkingLandUnit.DeathThread(self, overkillRatio, instigator)
        end
        return finished(self, overkillRatio, instigator)
    end
end
