
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the Scathis
-- throws its shells in a very steep arc (about 77 degrees), and its barrel could rise 45 degrees from its rest at 35. Where
-- the ground under it leaned back from its target by a few degrees, the barrel stopped at its end just short of the aim, and
-- the gun waited there for good: of 48 placed over a map, 24 never fired, before a move or after it. The barrel may go
-- as far as the slope asks for.
-- Its six barrels stand open round a drum like petals and are raised together, by an angle that is measured anew on the barrel
-- in front each time the gun opens. A shot broken off (the target dies while the barrels rise or the drum turns) left the drum
-- a barrel behind the script's count, so the angle was then measured on a barrel that looks elsewhere, and a set of
-- rotators was left on the barrels for good: after some minutes of such fire barrels lay flat or stood in the ground. The angle
-- at rest is always the same: it is kept from the first time, one set is used, and the drum follows the count.
do
    local Gun = TypeClass.Weapons.Gun01
    TypeClass.Weapons.Gun01 = Class(Gun) {
        GetTurretPitchMinMax = function(self)
            local low, high = Gun.GetTurretPitchMinMax(self)
            return low, math.max(high, 75)
        end,
        CreateProjectileAtMuzzle = function(self, muzzle)
            if self.initialaim and self.basediftorest and self.Rotator then
                if not self.PitchRotators[1] then
                    for n = 1, 6 do
                        local tilt = CreateRotator(self.unit, 'Turret_Barrel_' .. string.sub('FEDCBA', n, n) .. '_B01', 'x')
                        tilt:SetSpeed(30)
                        tilt:SetGoal(0)
                        self.unit.Trash:Add(tilt)
                        self.PitchRotators[n] = tilt
                    end
                end
                self.initialaim = false
                self.losttarget = true
            end
            if self.Rotator then
                self.Goal = 60 * (self.currentbarrel - 1)
                self.Rotator:SetGoal(self.Goal)
            end
            return Gun.CreateProjectileAtMuzzle(self, muzzle)
        end,
    }
end
