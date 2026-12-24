
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a radar
-- shot down in the very beat it was finished has no turning dishes yet. Its OnIntelDisabled ended there with an error, and
-- with it OnKilled: the dead radar stayed for the rest of the match. (What is put in goes out again: OnIntelEnabled makes
-- the dishes only where there are none.)
-- (The class is made anew, not changed: its states, the upgrade under way among them, take their functions as it is made.)
do
    local Before = TypeClass
    local names = { 'Dish1Rotator', 'Dish2Rotator', 'Dish3Rotator', 'MainRotator' }
    TypeClass = Class(Before) {
        OnIntelDisabled = function(self)
            local none = { SetTargetSpeed = function() end, SetAccel = function() end }
            for _, name in names do
                if not self[name] then self[name] = none end
            end
            Before.OnIntelDisabled(self)
            for _, name in names do
                if self[name] == none then self[name] = nil end
            end
        end,
    }
    URB3104 = TypeClass  -- (a mod's hook may start from it)
end
