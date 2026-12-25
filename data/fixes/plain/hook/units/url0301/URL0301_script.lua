-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- cloak stands on the stealth upgrade and goes with it, but taking it off left the stealth on, and free. Switched off at that
-- moment, either one stayed off when it was bought again, until its button was pressed.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        CreateEnhancement = function(self, enh)
            if enh == 'CloakingGeneratorRemove' or enh == 'StealthGeneratorRemove' then
                if self:GetScriptBit('RULEUTC_CloakToggle') then self:SetScriptBit('RULEUTC_CloakToggle', false) end
                if enh == 'CloakingGeneratorRemove' and self.StealthGiven then
                    self:DisableUnitIntel('RadarStealth')
                    self:DisableUnitIntel('SonarStealth')
                end
                self.StealthGiven = nil
            elseif enh == 'StealthGenerator' then
                self.StealthGiven = true
            elseif enh == 'CloakingGenerator' and not self.StealthGiven and not self:HasEnhancement('StealthGenerator') then     -- (given away or captured: only its last upgrade is made again)
                self:CreateEnhancement('StealthGenerator')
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

-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- support commander's repair upgrade was gone with the next veteran level, for which the repair is worked out anew; and buying
-- or removing it took away what the levels had given. It counts as the other upgrades' repair does now, with the same amount.
do
    local Before = TypeClass
    local name = 'CybranSCURepair'
    TypeClass = Class(Before) {
        CreateEnhancement = function(self, enh)
            Before.CreateEnhancement(self, enh)
            if enh == 'SelfRepairSystem' then
                local bp = self:GetBlueprint()
                if not Buffs[name] then
                    BuffBlueprint {
                        Name = name, DisplayName = name, BuffType = string.upper(name), Stacks = 'ALWAYS', Duration = -1,
                        Affects = { Regen = { Add = (bp.Enhancements[enh].NewRegenRate or 0) - (bp.Defense.RegenRate or 0), Mult = 1 } },
                    }
                end
                if not Buff.HasBuff(self, name) then Buff.ApplyBuff(self, name) end
            elseif enh == 'SelfRepairSystemRemove' and Buff.HasBuff(self, name) then
                Buff.RemoveBuff(self, name)
            end
        end,
    }
    URL0301 = TypeClass
end
