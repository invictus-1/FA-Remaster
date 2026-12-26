
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the Cybran's
-- heavy mobile artillery throws its shells in the high arc, and its barrel stopped at 75 degrees over the unit's own deck. On ground that
-- falls toward the target by some 15 degrees or more the deck leans with it, the arc asks for more than that, and the
-- gun kept its target and never fired. The barrel may go as far as a slope the unit can stand on asks for.
do
    local Gun = TypeClass.Weapons.MainGun
    TypeClass.Weapons.MainGun = Class(Gun) {
        GetTurretPitchMinMax = function(self)
            local low, high = Gun.GetTurretPitchMinMax(self)
            return low, math.max(high, 115)
        end,
    }
end
