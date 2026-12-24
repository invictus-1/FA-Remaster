-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a stun
-- with a radius was dealt through the unit that had fired. Was it gone before the hit (a Shimmer shot down over its
-- target), nobody was stunned.
do
    local before = Projectile.DoUnitImpactBuffs
    local function DoUnitImpactBuffs(self, target)
        if self:GetLauncher() then return before(self, target) end
        local army, here = self:GetArmy(), self:GetPosition()
        for _, v in self.DamageData.Buffs or {} do
            local r = v.Radius or 0
            if v.BuffType == 'STUN' and v.Add.OnImpact == true and r > 0 then
                local one = { BuffType = 'STUN', Duration = v.Duration, TargetAllow = v.TargetAllow, TargetDisallow = v.TargetDisallow }
                for _, unit in GetUnitsInRect(Rect(here[1] - r, here[3] - r, here[1] + r, here[3] + r)) or {} do
                    if not unit:IsDead() and not IsAlly(army, unit:GetArmy()) and VDist3(here, unit:GetPosition()) <= r then unit:AddBuff(one) end
                end
            elseif v.Add.OnImpact == true and v.AppliedToTarget == true and r == 0 and target and IsUnit(target) then
                target:AddBuff(v)       -- (as before: this kind never asked for the launcher)
            end
        end
    end
    -- (the class's own table for itself, its __spec for the classes made from it)
    Projectile.DoUnitImpactBuffs, Projectile.__spec.DoUnitImpactBuffs = DoUnitImpactBuffs, DoUnitImpactBuffs
end
