
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the Scathis
-- throws its shells in a very steep arc (about 77 degrees), and its barrel could rise 45 degrees from its rest at 35. Where
-- the ground under it leaned back from its target by a few degrees, the barrel stopped at its end just short of the aim, and
-- the gun waited there for good: of 48 placed over a map, 24 never fired, before a move or after it. The barrel may go
-- as far as the slope asks for.
do
    local Gun = TypeClass.Weapons.Gun01
    TypeClass.Weapons.Gun01 = Class(Gun) {
        GetTurretPitchMinMax = function(self)
            local low, high = Gun.GetTurretPitchMinMax(self)
            return low, math.max(high, 75)
        end,
    }
end
