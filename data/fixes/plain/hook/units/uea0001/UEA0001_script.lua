
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a pod that a
-- script gave to another army, or made by itself, has no commander / station it belongs to. Its OnKilled tells that one first and ended
-- there with an error: the dead pod stayed for the rest of the match.
do
    local killed = TypeClass.OnKilled
    TypeClass.OnKilled = function(self, instigator, type, overkillRatio)
        if not self.Parent then
            self.Parent = { NotifyOfPodDeath = function() end }
        end
        return killed(self, instigator, type, overkillRatio)
    end
end
