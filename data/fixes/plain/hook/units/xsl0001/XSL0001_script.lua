-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): an
-- upgrade that widens the blast took back another amount than it had given when it was removed.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        CreateEnhancement = function(self, enh)
            Before.CreateEnhancement(self, enh)
            if enh == 'BlastAttackRemove' then
                local bp = self:GetBlueprint().Enhancements
                self:GetWeaponByLabel('ChronotronCannon'):AddDamageRadiusMod(-(bp.BlastAttack.NewDamageRadius or 5) - (bp.BlastAttackRemove.NewDamageRadius or 5))
            end
        end,
    }
    XSL0001 = TypeClass
end
