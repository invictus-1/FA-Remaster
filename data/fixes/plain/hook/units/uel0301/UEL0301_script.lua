-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): an
-- upgrade that widens the blast took back another amount than it had given when it was removed.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        CreateEnhancement = function(self, enh)
            Before.CreateEnhancement(self, enh)
            if enh == 'ShieldGeneratorField' then self:AddToggleCap('RULEUTC_ShieldToggle') end     -- (given away: only the last upgrade is made again, and its shield had no button)
            if enh == 'HighExplosiveOrdnanceRemove' then
                local bp = self:GetBlueprint().Enhancements
                self:GetWeaponByLabel('RightHeavyPlasmaCannon'):AddDamageRadiusMod(-(bp.HighExplosiveOrdnance.NewDamageRadius or 0) - (bp.HighExplosiveOrdnanceRemove.NewDamageRadius or 0))
            end
        end,
    }
    UEL0301 = TypeClass
end
