-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- orb hardly turned any more once the shield had been off.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        OnShieldEnabled = function(self)
            if self.OrbManip1 then self.OrbManip1:SetSpinDown(false) end
            if self.OrbManip2 then self.OrbManip2:SetSpinDown(false) end
            Before.OnShieldEnabled(self)
        end,
    }
    UAB4301 = TypeClass
end
