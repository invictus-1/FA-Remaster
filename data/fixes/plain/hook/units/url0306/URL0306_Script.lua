-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): switched
-- off and on quickly, the glow was made several times and only the last one was ever taken away.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        OnIntelEnabled = function(self)
            if self.IntelEffectsBag then EffectUtil.CleanupEffectBag(self, 'IntelEffectsBag') end
            Before.OnIntelEnabled(self)
        end,
    }
    URL0306 = TypeClass
end
