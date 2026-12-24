-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- rings hardly turned any more after an upgrade that was taken back.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        OnShieldEnabled = function(self)
            if self.Rotator1 then self.Rotator1:SetSpinDown(false) end
            if self.Rotator2 then self.Rotator2:SetSpinDown(false) end
            Before.OnShieldEnabled(self)
        end,
    }
    UEB4202 = TypeClass
end
