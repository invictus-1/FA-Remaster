
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a satellite
-- that was given to another army has no station it belongs to. Its OnKilled takes that one down with it and ended there
-- with an error, before the satellite's own end.
do
    local killed = TypeClass.OnKilled
    TypeClass.OnKilled = function(self, instigator, type, overkillRatio)
        if not self.Parent then
            self.Parent = { Kill = function() end }
        end
        return killed(self, instigator, type, overkillRatio)
    end
end
