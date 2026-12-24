-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- support commander's repair upgrade was gone with the next veteran level, for which the repair is worked out anew; and buying
-- or removing it took away what the levels had given. It counts as the other upgrades' repair does now, with the same amount.
do
    local Before = TypeClass
    local name = 'AeonSCURepair'
    TypeClass = Class(Before) {
        CreateEnhancement = function(self, enh)
            Before.CreateEnhancement(self, enh)
            if enh == 'ShieldHeavy' then self:AddToggleCap('RULEUTC_ShieldToggle') end      -- (given away: only the last upgrade is made again, and its shield had no button)
            if enh == 'SystemIntegrityCompensator' then
                local bp = self:GetBlueprint()
                if not Buffs[name] then
                    BuffBlueprint {
                        Name = name, DisplayName = name, BuffType = string.upper(name), Stacks = 'ALWAYS', Duration = -1,
                        Affects = { Regen = { Add = (bp.Enhancements[enh].NewRegenRate or 0) - (bp.Defense.RegenRate or 0), Mult = 1 } },
                    }
                end
                if not Buff.HasBuff(self, name) then Buff.ApplyBuff(self, name) end
            elseif enh == 'SystemIntegrityCompensatorRemove' and Buff.HasBuff(self, name) then
                Buff.RemoveBuff(self, name)
            end
        end,
    }
    UAL0301 = TypeClass
end
