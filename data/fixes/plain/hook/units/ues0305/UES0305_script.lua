
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a sonar ship
-- shot down while the upgrade that makes it is still under way has no thread for its sonar's effects yet. Its
-- DestroyIdleEffects ended there with an error, and with it OnKilled: the dead ship stayed for the rest of the match.
do
    local stop = TypeClass.DestroyIdleEffects
    TypeClass.DestroyIdleEffects = function(self)
        if not self.TimedSonarEffectsThread then
            self.TimedSonarEffectsThread = { Destroy = function() end }
        end
        return stop(self)
    end
end
