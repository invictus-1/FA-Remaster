-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- cloak stands on the stealth upgrade and goes with it, but taking it off left the stealth on, and free. Switched off at that
-- moment, a cloak bought again never came on.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        CreateEnhancement = function(self, enh)
            if enh == 'CloakingGeneratorRemove' then
                if self:GetScriptBit('RULEUTC_CloakToggle') then self:SetScriptBit('RULEUTC_CloakToggle', false) end
                self:DisableUnitIntel('RadarStealth')
                self:DisableUnitIntel('SonarStealth')
            end
            Before.CreateEnhancement(self, enh)
            if enh == 'FocusConvertorRemove' then      -- (it took nothing back: the damage stayed, and grew with each purchase)
                self:GetWeaponByLabel('RightDisintegrator'):AddDamageMod(-(self:GetBlueprint().Enhancements.FocusConvertor.NewDamageMod or 0))
            end
        end,
    }
    URL0301 = TypeClass
end
