-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- commander's second drone hangs on the first one's upgrade, and either one's death took the other with it. The one left stays.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        NotifyOfPodDeath = function(self, pod)
            local left = pod == 'RightPod' and self.LeftPod or self.RightPod
            if self.PodsGo or not left or left:BeenDestroyed() or left:IsDead() then
                self.HasRightPod = false
                return Before.NotifyOfPodDeath(self, pod)
            end
            self.LeftPod, self.RightPod = nil, nil      -- (what the removal below would kill)
            self:CreateEnhancement('RightPodRemove')
            TWalkingLandUnit.CreateEnhancement(self, 'LeftPod')     -- (the first drone's upgrade, without a new drone)
            self.LeftPod, self.HasLeftPod, self.HasRightPod = left, true, false
            left:SetParent(self, 'LeftPod')
            self:RequestRefreshUI()
        end,
        CreateEnhancement = function(self, enh)      -- (the upgrade itself is taken off: both go, as they did)
            local before = self.PodsGo
            if enh == 'LeftPodRemove' or enh == 'RightPodRemove' then self.PodsGo = true end
            Before.CreateEnhancement(self, enh)
            self.PodsGo = before
        end,
    }
    UEL0001 = TypeClass
end

-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- commander's repair upgrade was gone with the next veteran level, for which the repair is worked out anew; and buying
-- or removing it took away what the levels had given. It counts as the other upgrades' repair does now, with the same amount.
do
    local Before = TypeClass
    local name = 'UEFACURepair'
    TypeClass = Class(Before) {
        CreateEnhancement = function(self, enh)
            Before.CreateEnhancement(self, enh)
            if enh == 'DamageStablization' then
                local bp = self:GetBlueprint()
                if not Buffs[name] then
                    BuffBlueprint {
                        Name = name, DisplayName = name, BuffType = string.upper(name), Stacks = 'ALWAYS', Duration = -1,
                        Affects = { Regen = { Add = (bp.Enhancements[enh].NewRegenRate or 0) - (bp.Defense.RegenRate or 0), Mult = 1 } },
                    }
                end
                if not Buff.HasBuff(self, name) then Buff.ApplyBuff(self, name) end
            elseif enh == 'DamageStablizationRemove' and Buff.HasBuff(self, name) then
                Buff.RemoveBuff(self, name)
            end
        end,
    }
    UEL0001 = TypeClass
end
