-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a
-- large beam that left the ground (over water, onto a shield) went on burning marks into it at the last place.
do
    for _, class in getfenv(1) do
        if type(class) == 'table' and getmetatable(class) == Class and class.ScorchThread and class.OnImpact then
            local before = class.OnImpact
            local function OnImpact(self, impactType, targetEntity)
                if self.Scorching and impactType ~= 'Terrain' and impactType ~= 'Unit' then
                    KillThread(self.Scorching)
                    self.Scorching = nil
                end
                before(self, impactType, targetEntity)
            end
            class.OnImpact = OnImpact
            if rawget(class.__spec, 'OnImpact') then class.__spec.OnImpact = OnImpact end     -- (what classes made from it later will copy)
        end
    end
end
