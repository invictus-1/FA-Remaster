-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- cloak stands on the stealth upgrade and goes with it, but taking it off left the stealth on, and free. Switched off at that
-- moment, either one stayed off when it was bought again, until its button was pressed.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        CreateEnhancement = function(self, enh)
            if enh == 'CloakingGeneratorRemove' or enh == 'StealthGeneratorRemove' then
                if self:GetScriptBit('RULEUTC_CloakToggle') then self:SetScriptBit('RULEUTC_CloakToggle', false) end
                if enh == 'CloakingGeneratorRemove' and self.StealthGiven then      -- (one given away with its cloak has none)
                    self:DisableUnitIntel('RadarStealth')
                    self:DisableUnitIntel('SonarStealth')
                end
                self.StealthGiven = nil
            elseif enh == 'StealthGenerator' then
                self.StealthGiven = true
            end
            Before.CreateEnhancement(self, enh)
            if enh == 'CloakingGeneratorRemove' or enh == 'StealthGeneratorRemove' then      -- (a unit has no other upkeep)
                self:SetMaintenanceConsumptionInactive()
            end
            if enh == 'FocusConvertorRemove' then      -- (it took nothing back: the damage stayed, and grew with each purchase)
                self:GetWeaponByLabel('RightDisintegrator'):AddDamageMod(-(self:GetBlueprint().Enhancements.FocusConvertor.NewDamageMod or 0))
            end
        end,
    }
    URL0301 = TypeClass
end
