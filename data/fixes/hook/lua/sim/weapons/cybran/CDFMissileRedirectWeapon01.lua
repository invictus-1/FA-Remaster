-- FA Remastered, the engine's script fixes (docs/deviations.md 31). Joined to the end of /lua/sim/weapons/cybran/CDFMissileRedirectWeapon01.lua when Sim::fixes is on.

do
    -- When another gun took the missile first, this one had no target any more when its shot came: an error, in the middle of
    -- firing. The Loyalist's gun never came out of it; the cruiser's and the carrier's only when they lose a target later on.
    local Create = CDFMissileRedirectWeapon01.CreateProjectileAtMuzzle
    CDFMissileRedirectWeapon01.CreateProjectileAtMuzzle = function(self, muzzle)
        local missile = self:GetCurrentTarget()
        if not missile or IsDestroyed(missile) then return nil end
        return Create(self, muzzle)
    end
end
